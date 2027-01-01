#include "main.h"
#include "common.h"
#include "pc/src/game/immediateItem.h"
#include "pc/src/hud/ui_damage.h"
#include "pc/src/overlay_module.h"
#include "pc/src/host_format.h"
#include "gpu.h"
#include "../TITLE/TITLE.PRG/22C.h"
#include "../BATTLE/BATTLE.PRG/146C.h"
#include "../BATTLE/BATTLE.PRG/30DB0.h"
#include "../BATTLE/BATTLE.PRG/3A1A0.h"
#include "../ENDING/ENDING.PRG/D4.h"
#include "build/src/include/lbas.h"
#include "build/src/include/asset_ids.h"
extern int pc_asset_at(int lba, int* offset); /* asset_catalog.c */
extern int pc_asset_after(int base, int sectors);
extern int pc_overlay_kind_of(int asset); /* overlay_modules.c */
extern int pc_module_open(int asset);
extern const char* pc_asset_path(int id);
void pc_queue_trace(const char* event, const char* file, int slot, int detail); /* boot_sdk.c */
extern void pc_xa_attenuation(const unsigned char atv[4]); /* xa_audio.c: CD(L)->L, CD(L)->R, CD(R)->R, CD(R)->L */
extern void pc_xa_stream_start(int asset);
extern void pc_xa_stream_stop(void);
extern void pc_unimplemented(const char*) __attribute__((noreturn));
#include <libapi.h>
#include "pc/src/pad_input.h"
#include <libpad.h>
#include <libsnd.h>
#include <libspu.h>
#include <libgpu.h>
#include "pc/src/game_random.h"
#include "pc/src/psx_types.h"
#include "pc/src/gte_value.h"
#ifdef ROOD_PC
#endif

/* The overlay files' code and data are linked natively: a loader opens its module (vs_main_openOverlay: its statics restart), and
 * no overlay file is read. The main menu's background, which the original loaded after the main menu's code, is data: read here,
 * by vs_main_loadMenuBackground, outside the main menu's statics (its open would clear them). */
char vs_main_menuBackground[VS_MENUBG_BIN_SIZE] __attribute__((aligned(16)));
/* Whether slot 0 holds BATTLE.PRG (not TITLE or ENDING): ui_text.c's small-capital font. */
int pc_battle_overlay_loaded;

typedef struct {
    int active;
    int level;
    int levelStep;
    int targetLevel;
} padMotorLevel_t;

typedef struct {
    int mixedLevels[2];
    u_short active;
    u_short ownerTag;
    char* pattern;
    padMotorLevel_t smallMotor;
    int smallMotorCursor;
    int smallMotorTicks;
    padMotorLevel_t largeMotor;
} padAct_t;

typedef struct {
    char progress[6];
    short blendParams[5];
    int colorFixed[6];
    vs_render_ColorRgb8 baseColor;
} vs_render_ModelColorFade;

typedef struct {
    char unk4;
    char locked;
    struct clutAnimState_t {
        u_char active;
        u_char frame;
        u_char tick;
        u_char speed;
        u_char transitionMode;
        signed char transitionTargetR;
        signed char transitionTargetG;
        signed char transitionTargetB;
    } animState;
    struct ColorInfo {
        char r;
        char g;
        char b;
        char a;
        u_char rindex;
        u_char gindex;
        u_char bindex;
    } colorInfo[256];
    u_short clutBase[256];
} _clutSlot;

typedef struct {
    u_short uploadPending;
    u_short active;
    _clutSlot slots[14];
    u_char bgAnimActive;
    u_char bgAnimFrame;
    u_char bgAnimTick;
    u_char bgAnimSpeed;
    u_char bgTransitionMode;
    u_char unk7E95;
    short bgTransitionTargetR;
    short bgTransitionTargetG;
    short bgTransitionTargetB;
    int bgColors[5][6];
    vs_render_ColorRgb8 backgroundBaseColors[5];
    vs_render_ModelColorFade modelColorFades[17];
} _clutState_t;

enum diskState_e {
    diskIdle = 0,
    diskReadXaInit = 6,
    diskStreamXa = 7,
    diskStreamXaEnd = 9,
};

typedef struct {
    char state;
    int xaAsset;  /* the stream asset being played, and the disc volume word it began with */
    int xaVolume;
} vs_main_disk_t;

static void _padSetActData(int arg0, int arg1, int arg2);

static void _initCdQueue(void);
static void _diskReset(void);
static void _processCdQueue(void);
static void _loadMenuSound(void);
static void _asmNop(void);

typedef struct {
    char wLo;
    char wHi;
    char hLo;
    char hHi;
} imgHeader_t;

extern imgHeader_t _nowLoading_header;

char vs_input_vibrationPresets[] = { 1, 0, 0, 0, 8, 0, 0, 0, 7, 6, 0, 4, 1, 0, 0, 1, 17, 8, 2, 6, 255, 0,
    0, 0 };
int vs_main_titleScreenCount = 0;
int _soundAssets[] = { VS_WAVE0000_DAT_ASSET, VS_WAVE0001_DAT_ASSET, VS_WAVE0002_DAT_ASSET,
    VS_WAVE0003_DAT_ASSET, VS_WAVE0004_DAT_ASSET, VS_WAVE0005_DAT_ASSET, VS_WAVE0006_DAT_ASSET,
    VS_WAVE0007_DAT_ASSET, VS_WAVE0008_DAT_ASSET, VS_WAVE0009_DAT_ASSET, VS_WAVE0010_DAT_ASSET,
    VS_WAVE0011_DAT_ASSET, VS_WAVE0012_DAT_ASSET, VS_WAVE0013_DAT_ASSET, VS_WAVE0014_DAT_ASSET,
    VS_WAVE0015_DAT_ASSET, VS_WAVE0016_DAT_ASSET, VS_WAVE0017_DAT_ASSET, VS_WAVE0018_DAT_ASSET,
    VS_WAVE0019_DAT_ASSET, VS_WAVE0020_DAT_ASSET, VS_WAVE0021_DAT_ASSET, VS_WAVE0022_DAT_ASSET,
    VS_WAVE0023_DAT_ASSET, VS_WAVE0024_DAT_ASSET, VS_WAVE0025_DAT_ASSET, VS_WAVE0026_DAT_ASSET,
    VS_WAVE0027_DAT_ASSET, VS_WAVE0028_DAT_ASSET, VS_WAVE0029_DAT_ASSET, VS_WAVE0030_DAT_ASSET,
    VS_WAVE0031_DAT_ASSET, VS_WAVE0032_DAT_ASSET, VS_WAVE0033_DAT_ASSET, VS_WAVE0034_DAT_ASSET,
    VS_WAVE0035_DAT_ASSET, VS_WAVE0036_DAT_ASSET, VS_WAVE0037_DAT_ASSET, VS_WAVE0038_DAT_ASSET,
    VS_WAVE0039_DAT_ASSET, VS_WAVE0040_DAT_ASSET, VS_WAVE0041_DAT_ASSET, VS_WAVE0042_DAT_ASSET,
    VS_WAVE0043_DAT_ASSET, VS_WAVE0044_DAT_ASSET, VS_WAVE0045_DAT_ASSET, VS_WAVE0046_DAT_ASSET,
    VS_WAVE0047_DAT_ASSET, VS_WAVE0048_DAT_ASSET, VS_WAVE0049_DAT_ASSET, VS_WAVE0050_DAT_ASSET,
    VS_WAVE0051_DAT_ASSET, VS_WAVE0052_DAT_ASSET, VS_WAVE0053_DAT_ASSET, VS_WAVE0054_DAT_ASSET,
    VS_WAVE0055_DAT_ASSET, VS_WAVE0056_DAT_ASSET, VS_WAVE0057_DAT_ASSET, VS_WAVE0058_DAT_ASSET,
    VS_WAVE0059_DAT_ASSET, VS_WAVE0060_DAT_ASSET, VS_WAVE0061_DAT_ASSET, VS_WAVE0062_DAT_ASSET,
    VS_WAVE0063_DAT_ASSET, VS_WAVE0064_DAT_ASSET, VS_WAVE0065_DAT_ASSET, VS_WAVE0066_DAT_ASSET,
    VS_WAVE0067_DAT_ASSET, VS_WAVE0068_DAT_ASSET, VS_WAVE0069_DAT_ASSET, VS_WAVE0070_DAT_ASSET,
    VS_WAVE0071_DAT_ASSET, VS_WAVE0072_DAT_ASSET, VS_WAVE0073_DAT_ASSET, VS_WAVE0074_DAT_ASSET,
    VS_WAVE0075_DAT_ASSET, VS_WAVE0076_DAT_ASSET, VS_WAVE0077_DAT_ASSET, VS_WAVE0078_DAT_ASSET,
    VS_WAVE0079_DAT_ASSET, VS_WAVE0080_DAT_ASSET, VS_WAVE0081_DAT_ASSET, VS_WAVE0082_DAT_ASSET,
    VS_WAVE0083_DAT_ASSET, VS_WAVE0084_DAT_ASSET, VS_WAVE0085_DAT_ASSET, VS_WAVE0086_DAT_ASSET,
    VS_WAVE0087_DAT_ASSET, VS_WAVE0088_DAT_ASSET, VS_WAVE0089_DAT_ASSET, VS_WAVE0090_DAT_ASSET,
    VS_WAVE0091_DAT_ASSET, VS_WAVE0092_DAT_ASSET, VS_WAVE0093_DAT_ASSET, VS_WAVE0094_DAT_ASSET,
    VS_WAVE0095_DAT_ASSET, VS_WAVE0096_DAT_ASSET, VS_WAVE0097_DAT_ASSET, VS_WAVE0098_DAT_ASSET,
    VS_WAVE0099_DAT_ASSET };
int _musicAssets[] = { VS_MUSIC000_DAT_ASSET, VS_MUSIC001_DAT_ASSET, VS_MUSIC002_DAT_ASSET,
    VS_MUSIC003_DAT_ASSET, VS_MUSIC004_DAT_ASSET, VS_MUSIC005_DAT_ASSET, VS_MUSIC006_DAT_ASSET,
    VS_MUSIC007_DAT_ASSET, VS_MUSIC008_DAT_ASSET, VS_MUSIC009_DAT_ASSET, VS_MUSIC010_DAT_ASSET,
    VS_MUSIC011_DAT_ASSET, VS_MUSIC012_DAT_ASSET, VS_MUSIC013_DAT_ASSET, VS_MUSIC014_DAT_ASSET,
    VS_MUSIC015_DAT_ASSET, VS_MUSIC016_DAT_ASSET, VS_MUSIC017_DAT_ASSET, VS_MUSIC018_DAT_ASSET,
    VS_MUSIC019_DAT_ASSET, VS_MUSIC020_DAT_ASSET, VS_MUSIC021_DAT_ASSET, VS_MUSIC022_DAT_ASSET,
    VS_MUSIC023_DAT_ASSET, VS_MUSIC024_DAT_ASSET, VS_MUSIC025_DAT_ASSET, VS_MUSIC026_DAT_ASSET,
    VS_MUSIC027_DAT_ASSET, VS_MUSIC028_DAT_ASSET, VS_MUSIC029_DAT_ASSET, VS_MUSIC030_DAT_ASSET,
    VS_MUSIC031_DAT_ASSET, VS_MUSIC032_DAT_ASSET, VS_MUSIC033_DAT_ASSET, VS_MUSIC034_DAT_ASSET,
    VS_MUSIC035_DAT_ASSET, VS_MUSIC036_DAT_ASSET, VS_MUSIC037_DAT_ASSET, VS_MUSIC038_DAT_ASSET,
    VS_MUSIC039_DAT_ASSET, VS_MUSIC040_DAT_ASSET, VS_MUSIC041_DAT_ASSET, VS_MUSIC042_DAT_ASSET,
    VS_MUSIC043_DAT_ASSET, VS_MUSIC044_DAT_ASSET, VS_MUSIC045_DAT_ASSET, VS_MUSIC046_DAT_ASSET,
    VS_MUSIC047_DAT_ASSET, VS_MUSIC048_DAT_ASSET, VS_MUSIC049_DAT_ASSET, VS_MUSIC050_DAT_ASSET,
    VS_MUSIC051_DAT_ASSET, VS_MUSIC052_DAT_ASSET, VS_MUSIC053_DAT_ASSET, VS_MUSIC054_DAT_ASSET,
    VS_MUSIC055_DAT_ASSET, VS_MUSIC056_DAT_ASSET, VS_MUSIC057_DAT_ASSET, VS_MUSIC058_DAT_ASSET,
    VS_MUSIC059_DAT_ASSET, VS_MUSIC060_DAT_ASSET, VS_MUSIC061_DAT_ASSET, VS_MUSIC062_DAT_ASSET,
    VS_MUSIC063_DAT_ASSET, VS_MUSIC064_DAT_ASSET, VS_MUSIC065_DAT_ASSET, VS_MUSIC066_DAT_ASSET,
    VS_MUSIC067_DAT_ASSET, VS_MUSIC068_DAT_ASSET, VS_MUSIC069_DAT_ASSET, VS_MUSIC070_DAT_ASSET,
    VS_MUSIC071_DAT_ASSET, VS_MUSIC072_DAT_ASSET, VS_MUSIC073_DAT_ASSET, VS_MUSIC074_DAT_ASSET,
    VS_MUSIC075_DAT_ASSET, VS_MUSIC076_DAT_ASSET, VS_MUSIC077_DAT_ASSET, VS_MUSIC078_DAT_ASSET,
    VS_MUSIC079_DAT_ASSET, VS_MUSIC080_DAT_ASSET, VS_MUSIC081_DAT_ASSET, VS_MUSIC082_DAT_ASSET,
    VS_MUSIC083_DAT_ASSET, VS_MUSIC084_DAT_ASSET, VS_MUSIC085_DAT_ASSET, VS_MUSIC086_DAT_ASSET,
    VS_MUSIC087_DAT_ASSET, VS_MUSIC088_DAT_ASSET, VS_MUSIC089_DAT_ASSET, VS_MUSIC090_DAT_ASSET,
    VS_MUSIC091_DAT_ASSET, VS_MUSIC092_DAT_ASSET, VS_MUSIC093_DAT_ASSET, VS_MUSIC094_DAT_ASSET,
    VS_MUSIC095_DAT_ASSET, VS_MUSIC096_DAT_ASSET, VS_MUSIC097_DAT_ASSET, VS_MUSIC098_DAT_ASSET,
    VS_MUSIC099_DAT_ASSET, VS_MUSIC100_DAT_ASSET, VS_MUSIC101_DAT_ASSET, VS_MUSIC100_DAT_ASSET,
    VS_MUSIC100_DAT_ASSET, VS_MUSIC100_DAT_ASSET, VS_MUSIC100_DAT_ASSET, VS_MUSIC100_DAT_ASSET,
    VS_MUSIC100_DAT_ASSET, VS_MUSIC100_DAT_ASSET, VS_MUSIC100_DAT_ASSET, VS_MUSIC110_DAT_ASSET,
    VS_MUSIC111_DAT_ASSET, VS_MUSIC112_DAT_ASSET, VS_MUSIC113_DAT_ASSET, VS_MUSIC114_DAT_ASSET,
    VS_MUSIC115_DAT_ASSET, VS_MUSIC116_DAT_ASSET, VS_MUSIC117_DAT_ASSET, VS_MUSIC118_DAT_ASSET,
    VS_MUSIC119_DAT_ASSET, VS_MUSIC120_DAT_ASSET, VS_MUSIC121_DAT_ASSET, VS_MUSIC122_DAT_ASSET,
    VS_MUSIC123_DAT_ASSET, VS_MUSIC124_DAT_ASSET, VS_MUSIC125_DAT_ASSET, VS_MUSIC126_DAT_ASSET,
    VS_MUSIC127_DAT_ASSET, VS_MUSIC128_DAT_ASSET, VS_MUSIC129_DAT_ASSET, VS_MUSIC130_DAT_ASSET,
    VS_MUSIC131_DAT_ASSET, VS_MUSIC132_DAT_ASSET, VS_MUSIC133_DAT_ASSET, VS_MUSIC134_DAT_ASSET,
    VS_MUSIC135_DAT_ASSET, VS_MUSIC136_DAT_ASSET, VS_MUSIC137_DAT_ASSET, VS_MUSIC138_DAT_ASSET,
    VS_MUSIC139_DAT_ASSET, VS_MUSIC140_DAT_ASSET, VS_MUSIC141_DAT_ASSET, VS_MUSIC142_DAT_ASSET,
    VS_MUSIC143_DAT_ASSET, VS_MUSIC144_DAT_ASSET, VS_MUSIC145_DAT_ASSET, VS_MUSIC146_DAT_ASSET,
    VS_MUSIC147_DAT_ASSET, VS_MUSIC148_DAT_ASSET, VS_MUSIC149_DAT_ASSET, VS_MUSIC150_DAT_ASSET,
    VS_MUSIC151_DAT_ASSET, VS_MUSIC152_DAT_ASSET, VS_MUSIC153_DAT_ASSET, VS_MUSIC154_DAT_ASSET,
    VS_MUSIC155_DAT_ASSET, VS_MUSIC156_DAT_ASSET, VS_MUSIC157_DAT_ASSET, VS_MUSIC158_DAT_ASSET,
    VS_MUSIC159_DAT_ASSET, VS_MUSIC160_DAT_ASSET, VS_MUSIC161_DAT_ASSET, VS_MUSIC162_DAT_ASSET,
    VS_MUSIC163_DAT_ASSET, VS_MUSIC164_DAT_ASSET, VS_MUSIC165_DAT_ASSET, VS_MUSIC166_DAT_ASSET,
    VS_MUSIC167_DAT_ASSET, VS_MUSIC168_DAT_ASSET, VS_MUSIC169_DAT_ASSET, VS_MUSIC170_DAT_ASSET,
    VS_MUSIC171_DAT_ASSET, VS_MUSIC172_DAT_ASSET, VS_MUSIC173_DAT_ASSET, VS_MUSIC174_DAT_ASSET,
    VS_MUSIC175_DAT_ASSET, VS_MUSIC176_DAT_ASSET, VS_MUSIC177_DAT_ASSET, VS_MUSIC178_DAT_ASSET,
    VS_MUSIC179_DAT_ASSET, VS_MUSIC180_DAT_ASSET, VS_MUSIC181_DAT_ASSET, VS_MUSIC182_DAT_ASSET,
    VS_MUSIC183_DAT_ASSET, VS_MUSIC184_DAT_ASSET, VS_MUSIC185_DAT_ASSET, VS_MUSIC186_DAT_ASSET,
    VS_MUSIC187_DAT_ASSET, VS_MUSIC188_DAT_ASSET, VS_MUSIC189_DAT_ASSET, VS_MUSIC190_DAT_ASSET,
    VS_MUSIC191_DAT_ASSET, VS_MUSIC192_DAT_ASSET, VS_MUSIC193_DAT_ASSET, VS_MUSIC194_DAT_ASSET,
    VS_MUSIC195_DAT_ASSET, VS_MUSIC196_DAT_ASSET, VS_MUSIC197_DAT_ASSET, VS_MUSIC198_DAT_ASSET,
    VS_MUSIC199_DAT_ASSET };
int _seAssets[] = { VS_SEP00000_DAT_ASSET, VS_SEP00001_DAT_ASSET, VS_SEP00002_DAT_ASSET,
    VS_SEP00003_DAT_ASSET, VS_SEP00004_DAT_ASSET, VS_SEP00005_DAT_ASSET, VS_SEP00006_DAT_ASSET,
    VS_SEP00007_DAT_ASSET, VS_SEP00008_DAT_ASSET, VS_SEP00009_DAT_ASSET, VS_SEP00010_DAT_ASSET,
    VS_SEP00011_DAT_ASSET, VS_SEP00012_DAT_ASSET, VS_SEP00013_DAT_ASSET, VS_SEP00014_DAT_ASSET,
    VS_SEP00015_DAT_ASSET, VS_SEP00016_DAT_ASSET, VS_SEP00017_DAT_ASSET, VS_SEP00018_DAT_ASSET,
    VS_SEP00019_DAT_ASSET, VS_SEP00020_DAT_ASSET, VS_SEP00021_DAT_ASSET, VS_SEP00022_DAT_ASSET,
    VS_SEP00023_DAT_ASSET, VS_SEP00024_DAT_ASSET, VS_SEP00025_DAT_ASSET, VS_SEP00026_DAT_ASSET,
    VS_SEP00027_DAT_ASSET, VS_SEP00028_DAT_ASSET, VS_SEP00029_DAT_ASSET, VS_SEP00030_DAT_ASSET,
    VS_SEP00031_DAT_ASSET, VS_SEP00032_DAT_ASSET, VS_SEP00033_DAT_ASSET, VS_SEP00034_DAT_ASSET,
    VS_SEP00035_DAT_ASSET, VS_SEP00036_DAT_ASSET, VS_SEP00037_DAT_ASSET, VS_SEP00038_DAT_ASSET,
    VS_SEP00039_DAT_ASSET, VS_SEP00040_DAT_ASSET, VS_SEP00041_DAT_ASSET, VS_SEP00042_DAT_ASSET,
    VS_SEP00043_DAT_ASSET, VS_SEP00044_DAT_ASSET, VS_SEP00045_DAT_ASSET, VS_SEP00046_DAT_ASSET,
    VS_SEP00047_DAT_ASSET, VS_SEP00048_DAT_ASSET, VS_SEP00049_DAT_ASSET, VS_SEP00050_DAT_ASSET,
    VS_SEP00051_DAT_ASSET, VS_SEP00052_DAT_ASSET, VS_SEP00053_DAT_ASSET, VS_SEP00054_DAT_ASSET,
    VS_SEP00055_DAT_ASSET, VS_SEP00056_DAT_ASSET, VS_SEP00057_DAT_ASSET, VS_SEP00058_DAT_ASSET,
    VS_SEP00059_DAT_ASSET, VS_SEP00060_DAT_ASSET, VS_SEP00061_DAT_ASSET, VS_SEP00062_DAT_ASSET,
    VS_SEP00063_DAT_ASSET, VS_SEP00064_DAT_ASSET, VS_SEP00065_DAT_ASSET, VS_SEP00066_DAT_ASSET,
    VS_SEP00067_DAT_ASSET, VS_SEP00068_DAT_ASSET, VS_SEP00069_DAT_ASSET, VS_SEP00070_DAT_ASSET,
    VS_SEP00071_DAT_ASSET, VS_SEP00072_DAT_ASSET, VS_SEP00073_DAT_ASSET, VS_SEP00074_DAT_ASSET,
    VS_SEP00075_DAT_ASSET, VS_SEP00076_DAT_ASSET, VS_SEP00077_DAT_ASSET, VS_SEP00078_DAT_ASSET,
    VS_SEP00079_DAT_ASSET, VS_SEP00080_DAT_ASSET, VS_SEP00081_DAT_ASSET, VS_SEP00082_DAT_ASSET,
    VS_SEP00083_DAT_ASSET, VS_SEP00084_DAT_ASSET, VS_SEP00085_DAT_ASSET, VS_SEP00086_DAT_ASSET,
    VS_SEP00087_DAT_ASSET, VS_SEP00088_DAT_ASSET, VS_SEP00089_DAT_ASSET, VS_SEP00090_DAT_ASSET,
    VS_SEP00091_DAT_ASSET, VS_SEP00092_DAT_ASSET, VS_SEP00093_DAT_ASSET, VS_SEP00094_DAT_ASSET,
    VS_SEP00095_DAT_ASSET, VS_SEP00096_DAT_ASSET, VS_SEP00097_DAT_ASSET, VS_SEP00098_DAT_ASSET,
    VS_SEP00099_DAT_ASSET };
int _soundFileSizes[] = { VS_WAVE0000_DAT_SIZE, VS_WAVE0001_DAT_SIZE,
    VS_WAVE0002_DAT_SIZE, VS_WAVE0003_DAT_SIZE, VS_WAVE0004_DAT_SIZE,
    VS_WAVE0005_DAT_SIZE, VS_WAVE0006_DAT_SIZE, VS_WAVE0007_DAT_SIZE,
    VS_WAVE0008_DAT_SIZE, VS_WAVE0009_DAT_SIZE, VS_WAVE0010_DAT_SIZE,
    VS_WAVE0011_DAT_SIZE, VS_WAVE0012_DAT_SIZE, VS_WAVE0013_DAT_SIZE,
    VS_WAVE0014_DAT_SIZE, VS_WAVE0015_DAT_SIZE, VS_WAVE0016_DAT_SIZE,
    VS_WAVE0017_DAT_SIZE, VS_WAVE0018_DAT_SIZE, VS_WAVE0019_DAT_SIZE,
    VS_WAVE0020_DAT_SIZE, VS_WAVE0021_DAT_SIZE, VS_WAVE0022_DAT_SIZE,
    VS_WAVE0023_DAT_SIZE, VS_WAVE0024_DAT_SIZE, VS_WAVE0025_DAT_SIZE,
    VS_WAVE0026_DAT_SIZE, VS_WAVE0027_DAT_SIZE, VS_WAVE0028_DAT_SIZE,
    VS_WAVE0029_DAT_SIZE, VS_WAVE0030_DAT_SIZE, VS_WAVE0031_DAT_SIZE,
    VS_WAVE0032_DAT_SIZE, VS_WAVE0033_DAT_SIZE, VS_WAVE0034_DAT_SIZE,
    VS_WAVE0035_DAT_SIZE, VS_WAVE0036_DAT_SIZE, VS_WAVE0037_DAT_SIZE,
    VS_WAVE0038_DAT_SIZE, VS_WAVE0039_DAT_SIZE, VS_WAVE0040_DAT_SIZE,
    VS_WAVE0041_DAT_SIZE, VS_WAVE0042_DAT_SIZE, VS_WAVE0043_DAT_SIZE,
    VS_WAVE0044_DAT_SIZE, VS_WAVE0045_DAT_SIZE, VS_WAVE0046_DAT_SIZE,
    VS_WAVE0047_DAT_SIZE, VS_WAVE0048_DAT_SIZE, VS_WAVE0049_DAT_SIZE,
    VS_WAVE0050_DAT_SIZE, VS_WAVE0051_DAT_SIZE, VS_WAVE0052_DAT_SIZE,
    VS_WAVE0053_DAT_SIZE, VS_WAVE0054_DAT_SIZE, VS_WAVE0055_DAT_SIZE,
    VS_WAVE0056_DAT_SIZE, VS_WAVE0057_DAT_SIZE, VS_WAVE0058_DAT_SIZE,
    VS_WAVE0059_DAT_SIZE, VS_WAVE0060_DAT_SIZE, VS_WAVE0061_DAT_SIZE,
    VS_WAVE0062_DAT_SIZE, VS_WAVE0063_DAT_SIZE, VS_WAVE0064_DAT_SIZE,
    VS_WAVE0065_DAT_SIZE, VS_WAVE0066_DAT_SIZE, VS_WAVE0067_DAT_SIZE,
    VS_WAVE0068_DAT_SIZE, VS_WAVE0069_DAT_SIZE, VS_WAVE0070_DAT_SIZE,
    VS_WAVE0071_DAT_SIZE, VS_WAVE0072_DAT_SIZE, VS_WAVE0073_DAT_SIZE,
    VS_WAVE0074_DAT_SIZE, VS_WAVE0075_DAT_SIZE, VS_WAVE0076_DAT_SIZE,
    VS_WAVE0077_DAT_SIZE, VS_WAVE0078_DAT_SIZE, VS_WAVE0079_DAT_SIZE,
    VS_WAVE0080_DAT_SIZE, VS_WAVE0081_DAT_SIZE, VS_WAVE0082_DAT_SIZE,
    VS_WAVE0083_DAT_SIZE, VS_WAVE0084_DAT_SIZE, VS_WAVE0085_DAT_SIZE,
    VS_WAVE0086_DAT_SIZE, VS_WAVE0087_DAT_SIZE, VS_WAVE0088_DAT_SIZE,
    VS_WAVE0089_DAT_SIZE, VS_WAVE0090_DAT_SIZE, VS_WAVE0091_DAT_SIZE,
    VS_WAVE0092_DAT_SIZE, VS_WAVE0093_DAT_SIZE, VS_WAVE0094_DAT_SIZE,
    VS_WAVE0095_DAT_SIZE, VS_WAVE0096_DAT_SIZE, VS_WAVE0097_DAT_SIZE,
    VS_WAVE0098_DAT_SIZE, VS_WAVE0099_DAT_SIZE };
int _musicFileSizes[] = { VS_MUSIC000_DAT_SIZE, VS_MUSIC001_DAT_SIZE,
    VS_MUSIC002_DAT_SIZE, VS_MUSIC003_DAT_SIZE, VS_MUSIC004_DAT_SIZE,
    VS_MUSIC005_DAT_SIZE, VS_MUSIC006_DAT_SIZE, VS_MUSIC007_DAT_SIZE,
    VS_MUSIC008_DAT_SIZE, VS_MUSIC009_DAT_SIZE, VS_MUSIC010_DAT_SIZE,
    VS_MUSIC011_DAT_SIZE, VS_MUSIC012_DAT_SIZE, VS_MUSIC013_DAT_SIZE,
    VS_MUSIC014_DAT_SIZE, VS_MUSIC015_DAT_SIZE, VS_MUSIC016_DAT_SIZE,
    VS_MUSIC017_DAT_SIZE, VS_MUSIC018_DAT_SIZE, VS_MUSIC019_DAT_SIZE,
    VS_MUSIC020_DAT_SIZE, VS_MUSIC021_DAT_SIZE, VS_MUSIC022_DAT_SIZE,
    VS_MUSIC023_DAT_SIZE, VS_MUSIC024_DAT_SIZE, VS_MUSIC025_DAT_SIZE,
    VS_MUSIC026_DAT_SIZE, VS_MUSIC027_DAT_SIZE, VS_MUSIC028_DAT_SIZE,
    VS_MUSIC029_DAT_SIZE, VS_MUSIC030_DAT_SIZE, VS_MUSIC031_DAT_SIZE,
    VS_MUSIC032_DAT_SIZE, VS_MUSIC033_DAT_SIZE, VS_MUSIC034_DAT_SIZE,
    VS_MUSIC035_DAT_SIZE, VS_MUSIC036_DAT_SIZE, VS_MUSIC037_DAT_SIZE,
    VS_MUSIC038_DAT_SIZE, VS_MUSIC039_DAT_SIZE, VS_MUSIC040_DAT_SIZE,
    VS_MUSIC041_DAT_SIZE, VS_MUSIC042_DAT_SIZE, VS_MUSIC043_DAT_SIZE,
    VS_MUSIC044_DAT_SIZE, VS_MUSIC045_DAT_SIZE, VS_MUSIC046_DAT_SIZE,
    VS_MUSIC047_DAT_SIZE, VS_MUSIC048_DAT_SIZE, VS_MUSIC049_DAT_SIZE,
    VS_MUSIC050_DAT_SIZE, VS_MUSIC051_DAT_SIZE, VS_MUSIC052_DAT_SIZE,
    VS_MUSIC053_DAT_SIZE, VS_MUSIC054_DAT_SIZE, VS_MUSIC055_DAT_SIZE,
    VS_MUSIC056_DAT_SIZE, VS_MUSIC057_DAT_SIZE, VS_MUSIC058_DAT_SIZE,
    VS_MUSIC059_DAT_SIZE, VS_MUSIC060_DAT_SIZE, VS_MUSIC061_DAT_SIZE,
    VS_MUSIC062_DAT_SIZE, VS_MUSIC063_DAT_SIZE, VS_MUSIC064_DAT_SIZE,
    VS_MUSIC065_DAT_SIZE, VS_MUSIC066_DAT_SIZE, VS_MUSIC067_DAT_SIZE,
    VS_MUSIC068_DAT_SIZE, VS_MUSIC069_DAT_SIZE, VS_MUSIC070_DAT_SIZE,
    VS_MUSIC071_DAT_SIZE, VS_MUSIC072_DAT_SIZE, VS_MUSIC073_DAT_SIZE,
    VS_MUSIC074_DAT_SIZE, VS_MUSIC075_DAT_SIZE, VS_MUSIC076_DAT_SIZE,
    VS_MUSIC077_DAT_SIZE, VS_MUSIC078_DAT_SIZE, VS_MUSIC079_DAT_SIZE,
    VS_MUSIC080_DAT_SIZE, VS_MUSIC081_DAT_SIZE, VS_MUSIC082_DAT_SIZE,
    VS_MUSIC083_DAT_SIZE, VS_MUSIC084_DAT_SIZE, VS_MUSIC085_DAT_SIZE,
    VS_MUSIC086_DAT_SIZE, VS_MUSIC087_DAT_SIZE, VS_MUSIC088_DAT_SIZE,
    VS_MUSIC089_DAT_SIZE, VS_MUSIC090_DAT_SIZE, VS_MUSIC091_DAT_SIZE,
    VS_MUSIC092_DAT_SIZE, VS_MUSIC093_DAT_SIZE, VS_MUSIC094_DAT_SIZE,
    VS_MUSIC095_DAT_SIZE, VS_MUSIC096_DAT_SIZE, VS_MUSIC097_DAT_SIZE,
    VS_MUSIC098_DAT_SIZE, VS_MUSIC099_DAT_SIZE, VS_MUSIC100_DAT_SIZE,
    VS_MUSIC101_DAT_SIZE, VS_MUSIC100_DAT_SIZE, VS_MUSIC100_DAT_SIZE,
    VS_MUSIC100_DAT_SIZE, VS_MUSIC100_DAT_SIZE, VS_MUSIC100_DAT_SIZE,
    VS_MUSIC100_DAT_SIZE, VS_MUSIC100_DAT_SIZE, VS_MUSIC100_DAT_SIZE,
    VS_MUSIC110_DAT_SIZE, VS_MUSIC111_DAT_SIZE, VS_MUSIC112_DAT_SIZE,
    VS_MUSIC113_DAT_SIZE, VS_MUSIC114_DAT_SIZE, VS_MUSIC115_DAT_SIZE,
    VS_MUSIC116_DAT_SIZE, VS_MUSIC117_DAT_SIZE, VS_MUSIC118_DAT_SIZE,
    VS_MUSIC119_DAT_SIZE, VS_MUSIC120_DAT_SIZE, VS_MUSIC121_DAT_SIZE,
    VS_MUSIC122_DAT_SIZE, VS_MUSIC123_DAT_SIZE, VS_MUSIC124_DAT_SIZE,
    VS_MUSIC125_DAT_SIZE, VS_MUSIC126_DAT_SIZE, VS_MUSIC127_DAT_SIZE,
    VS_MUSIC128_DAT_SIZE, VS_MUSIC129_DAT_SIZE, VS_MUSIC130_DAT_SIZE,
    VS_MUSIC131_DAT_SIZE, VS_MUSIC132_DAT_SIZE, VS_MUSIC133_DAT_SIZE,
    VS_MUSIC134_DAT_SIZE, VS_MUSIC135_DAT_SIZE, VS_MUSIC136_DAT_SIZE,
    VS_MUSIC137_DAT_SIZE, VS_MUSIC138_DAT_SIZE, VS_MUSIC139_DAT_SIZE,
    VS_MUSIC140_DAT_SIZE, VS_MUSIC141_DAT_SIZE, VS_MUSIC142_DAT_SIZE,
    VS_MUSIC143_DAT_SIZE, VS_MUSIC144_DAT_SIZE, VS_MUSIC145_DAT_SIZE,
    VS_MUSIC146_DAT_SIZE, VS_MUSIC147_DAT_SIZE, VS_MUSIC148_DAT_SIZE,
    VS_MUSIC149_DAT_SIZE, VS_MUSIC150_DAT_SIZE, VS_MUSIC151_DAT_SIZE,
    VS_MUSIC152_DAT_SIZE, VS_MUSIC153_DAT_SIZE, VS_MUSIC154_DAT_SIZE,
    VS_MUSIC155_DAT_SIZE, VS_MUSIC156_DAT_SIZE, VS_MUSIC157_DAT_SIZE,
    VS_MUSIC158_DAT_SIZE, VS_MUSIC159_DAT_SIZE, VS_MUSIC160_DAT_SIZE,
    VS_MUSIC161_DAT_SIZE, VS_MUSIC162_DAT_SIZE, VS_MUSIC163_DAT_SIZE,
    VS_MUSIC164_DAT_SIZE, VS_MUSIC165_DAT_SIZE, VS_MUSIC166_DAT_SIZE,
    VS_MUSIC167_DAT_SIZE, VS_MUSIC168_DAT_SIZE, VS_MUSIC169_DAT_SIZE,
    VS_MUSIC170_DAT_SIZE, VS_MUSIC171_DAT_SIZE, VS_MUSIC172_DAT_SIZE,
    VS_MUSIC173_DAT_SIZE, VS_MUSIC174_DAT_SIZE, VS_MUSIC175_DAT_SIZE,
    VS_MUSIC176_DAT_SIZE, VS_MUSIC177_DAT_SIZE, VS_MUSIC178_DAT_SIZE,
    VS_MUSIC179_DAT_SIZE, VS_MUSIC180_DAT_SIZE, VS_MUSIC181_DAT_SIZE,
    VS_MUSIC182_DAT_SIZE, VS_MUSIC183_DAT_SIZE, VS_MUSIC184_DAT_SIZE,
    VS_MUSIC185_DAT_SIZE, VS_MUSIC186_DAT_SIZE, VS_MUSIC187_DAT_SIZE,
    VS_MUSIC188_DAT_SIZE, VS_MUSIC189_DAT_SIZE, VS_MUSIC190_DAT_SIZE,
    VS_MUSIC191_DAT_SIZE, VS_MUSIC192_DAT_SIZE, VS_MUSIC193_DAT_SIZE,
    VS_MUSIC194_DAT_SIZE, VS_MUSIC195_DAT_SIZE, VS_MUSIC196_DAT_SIZE,
    VS_MUSIC197_DAT_SIZE, VS_MUSIC198_DAT_SIZE, VS_MUSIC199_DAT_SIZE };
int _seFileSizes[] = { VS_SEP00000_DAT_SIZE, VS_SEP00001_DAT_SIZE, VS_SEP00002_DAT_SIZE,
    VS_SEP00003_DAT_SIZE, VS_SEP00004_DAT_SIZE, VS_SEP00005_DAT_SIZE,
    VS_SEP00006_DAT_SIZE, VS_SEP00007_DAT_SIZE, VS_SEP00008_DAT_SIZE,
    VS_SEP00009_DAT_SIZE, VS_SEP00010_DAT_SIZE, VS_SEP00011_DAT_SIZE,
    VS_SEP00012_DAT_SIZE, VS_SEP00013_DAT_SIZE, VS_SEP00014_DAT_SIZE,
    VS_SEP00015_DAT_SIZE, VS_SEP00016_DAT_SIZE, VS_SEP00017_DAT_SIZE,
    VS_SEP00018_DAT_SIZE, VS_SEP00019_DAT_SIZE, VS_SEP00020_DAT_SIZE,
    VS_SEP00021_DAT_SIZE, VS_SEP00022_DAT_SIZE, VS_SEP00023_DAT_SIZE,
    VS_SEP00024_DAT_SIZE, VS_SEP00025_DAT_SIZE, VS_SEP00026_DAT_SIZE,
    VS_SEP00027_DAT_SIZE, VS_SEP00028_DAT_SIZE, VS_SEP00029_DAT_SIZE,
    VS_SEP00030_DAT_SIZE, VS_SEP00031_DAT_SIZE, VS_SEP00032_DAT_SIZE,
    VS_SEP00033_DAT_SIZE, VS_SEP00034_DAT_SIZE, VS_SEP00035_DAT_SIZE,
    VS_SEP00036_DAT_SIZE, VS_SEP00037_DAT_SIZE, VS_SEP00038_DAT_SIZE,
    VS_SEP00039_DAT_SIZE, VS_SEP00040_DAT_SIZE, VS_SEP00041_DAT_SIZE,
    VS_SEP00042_DAT_SIZE, VS_SEP00043_DAT_SIZE, VS_SEP00044_DAT_SIZE,
    VS_SEP00045_DAT_SIZE, VS_SEP00046_DAT_SIZE, VS_SEP00047_DAT_SIZE,
    VS_SEP00048_DAT_SIZE, VS_SEP00049_DAT_SIZE, VS_SEP00050_DAT_SIZE,
    VS_SEP00051_DAT_SIZE, VS_SEP00052_DAT_SIZE, VS_SEP00053_DAT_SIZE,
    VS_SEP00054_DAT_SIZE, VS_SEP00055_DAT_SIZE, VS_SEP00056_DAT_SIZE,
    VS_SEP00057_DAT_SIZE, VS_SEP00058_DAT_SIZE, VS_SEP00059_DAT_SIZE,
    VS_SEP00060_DAT_SIZE, VS_SEP00061_DAT_SIZE, VS_SEP00062_DAT_SIZE,
    VS_SEP00063_DAT_SIZE, VS_SEP00064_DAT_SIZE, VS_SEP00065_DAT_SIZE,
    VS_SEP00066_DAT_SIZE, VS_SEP00067_DAT_SIZE, VS_SEP00068_DAT_SIZE,
    VS_SEP00069_DAT_SIZE, VS_SEP00070_DAT_SIZE, VS_SEP00071_DAT_SIZE,
    VS_SEP00072_DAT_SIZE, VS_SEP00073_DAT_SIZE, VS_SEP00074_DAT_SIZE,
    VS_SEP00075_DAT_SIZE, VS_SEP00076_DAT_SIZE, VS_SEP00077_DAT_SIZE,
    VS_SEP00078_DAT_SIZE, VS_SEP00079_DAT_SIZE, VS_SEP00080_DAT_SIZE,
    VS_SEP00081_DAT_SIZE, VS_SEP00082_DAT_SIZE, VS_SEP00083_DAT_SIZE,
    VS_SEP00084_DAT_SIZE, VS_SEP00085_DAT_SIZE, VS_SEP00086_DAT_SIZE,
    VS_SEP00087_DAT_SIZE, VS_SEP00088_DAT_SIZE, VS_SEP00089_DAT_SIZE,
    VS_SEP00090_DAT_SIZE, VS_SEP00091_DAT_SIZE, VS_SEP00092_DAT_SIZE,
    VS_SEP00093_DAT_SIZE, VS_SEP00094_DAT_SIZE, VS_SEP00095_DAT_SIZE,
    VS_SEP00096_DAT_SIZE, VS_SEP00097_DAT_SIZE, VS_SEP00098_DAT_SIZE,
    VS_SEP00099_DAT_SIZE };
char _soundFileMap[] = { 0, 65, 66, 66, 68, 69, 67, 85, 68, 93, 69, 68, 0, 69, 69, 0, 69,
    69, 69, 69, 69, 68, 62, 61, 68, 68, 68, 68, 68, 57, 56, 72, 74, 77, 76, 86, 87, 80,
    88, 55, 70, 81, 70, 73, 75, 78, 89, 90, 79, 84, 10, 10, 10, 10, 11, 11, 11, 11, 12,
    12, 12, 12, 13, 13, 13, 13, 14, 14, 15, 15, 16, 16, 17, 17, 18, 18, 18, 18, 19, 19,
    19, 19, 20, 20, 21, 21, 21, 21, 22, 22, 22, 22, 23, 23, 23, 23, 24, 24, 25, 25, 25,
    25, 0, 0, 0, 0, 0, 85, 0, 0, 91, 91, 91, 91, 91, 91, 91, 0, 60, 94, 98, 95, 96, 97,
    97, 82, 83, 0, 0, 59, 58, 72, 74, 77, 76, 86, 87, 80, 88, 0, 0, 0, 0, 0, 0, 78, 89,
    90, 79, 84, 0, 99, 99, 99, 99, 92, 64, 64, 64, 54, 53, 53, 53, 53, 53, 63, 63, 63, 52,
    51, 50, 52, 49, 47, 46, 45, 45, 45, 44, 44, 43, 42, 41, 40, 39, 38, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0 };
signed char _animOffset16[][16] = {
    { 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 255 },
    { 254, 254, 254, 254, 254, 254, 254, 254, 255, 254, 254, 254, 254, 254, 254, 255 },
    { 254, 254, 254, 254, 254, 255, 254, 254, 254, 254, 255, 254, 254, 254, 254, 255 },
    { 254, 254, 254, 254, 255, 254, 254, 254, 255, 254, 254, 254, 255, 254, 254, 255 },
    { 254, 254, 254, 255, 254, 254, 255, 254, 254, 255, 254, 254, 255, 254, 254, 255 },
    { 254, 254, 255, 254, 254, 255, 254, 254, 255, 254, 255, 254, 254, 255, 254, 255 },
    { 254, 254, 255, 254, 255, 254, 255, 254, 254, 255, 254, 255, 254, 255, 254, 255 },
    { 254, 254, 255, 254, 255, 254, 255, 254, 255, 254, 255, 254, 255, 254, 255, 255 },
    { 254, 255, 254, 255, 254, 255, 254, 255, 255, 254, 255, 254, 255, 254, 255, 255 },
    { 254, 255, 254, 255, 255, 254, 255, 254, 255, 255, 254, 255, 255, 254, 255, 255 },
    { 254, 255, 255, 254, 255, 255, 254, 255, 255, 254, 255, 255, 254, 255, 255, 255 },
    { 254, 255, 255, 254, 255, 255, 255, 254, 255, 255, 255, 254, 255, 255, 255, 255 },
    { 254, 255, 255, 255, 255, 254, 255, 255, 255, 255, 254, 255, 255, 255, 255, 255 },
    { 254, 255, 255, 255, 255, 255, 255, 254, 255, 255, 255, 255, 255, 255, 255, 255 },
    { 254, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 },
    { 254, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0 },
    { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0 },
    { 255, 255, 255, 255, 255, 255, 255, 255, 0, 255, 255, 255, 255, 255, 255, 0 },
    { 255, 255, 255, 255, 255, 0, 255, 255, 255, 255, 0, 255, 255, 255, 255, 0 },
    { 255, 255, 255, 255, 0, 255, 255, 255, 0, 255, 255, 255, 0, 255, 255, 0 },
    { 255, 255, 255, 0, 255, 255, 0, 255, 255, 0, 255, 255, 0, 255, 255, 0 },
    { 255, 255, 0, 255, 255, 0, 255, 255, 0, 255, 0, 255, 255, 0, 255, 0 },
    { 255, 255, 0, 255, 0, 255, 0, 255, 255, 0, 255, 0, 255, 0, 255, 0 },
    { 255, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 0 },
    { 255, 0, 255, 0, 255, 0, 255, 0, 0, 255, 0, 255, 0, 255, 0, 0 },
    { 255, 0, 255, 0, 0, 255, 0, 255, 0, 0, 255, 0, 0, 255, 0, 0 },
    { 255, 0, 0, 255, 0, 0, 255, 0, 0, 255, 0, 0, 255, 0, 0, 0 },
    { 255, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 0 },
    { 255, 0, 0, 0, 0, 255, 0, 0, 0, 0, 255, 0, 0, 0, 0, 0 },
    { 255, 0, 0, 0, 0, 0, 0, 255, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 },
    { 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1 },
    { 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 },
    { 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1 },
    { 0, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1 },
    { 0, 0, 1, 0, 0, 1, 0, 1, 0, 0, 1, 0, 0, 1, 0, 1 },
    { 0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0, 1 },
    { 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1 },
    { 0, 1, 0, 1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1, 1 },
    { 0, 1, 0, 1, 1, 0, 1, 1, 0, 1, 0, 1, 1, 0, 1, 1 },
    { 0, 1, 1, 0, 1, 1, 0, 1, 1, 0, 1, 1, 0, 1, 1, 1 },
    { 0, 1, 1, 1, 0, 1, 1, 1, 0, 1, 1, 1, 0, 1, 1, 1 },
    { 0, 1, 1, 1, 1, 0, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1 },
    { 0, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1 },
    { 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 },
    { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 },
    { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2 },
    { 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2 },
    { 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 2, 1, 1, 1, 1, 2 },
    { 1, 1, 1, 2, 1, 1, 1, 2, 1, 1, 1, 2, 1, 1, 1, 2 },
    { 1, 1, 1, 2, 1, 1, 2, 1, 1, 2, 1, 1, 2, 1, 1, 2 },
    { 1, 1, 2, 1, 1, 2, 1, 2, 1, 1, 2, 1, 1, 2, 1, 2 },
    { 1, 1, 2, 1, 2, 1, 2, 1, 1, 2, 1, 2, 1, 2, 1, 2 },
    { 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2 },
    { 1, 2, 1, 2, 1, 2, 1, 2, 2, 1, 2, 1, 2, 1, 2, 2 },
    { 1, 2, 1, 2, 2, 1, 2, 2, 1, 2, 1, 2, 2, 1, 2, 2 },
    { 1, 2, 2, 1, 2, 2, 1, 2, 2, 1, 2, 2, 1, 2, 2, 2 },
    { 1, 2, 2, 2, 1, 2, 2, 2, 1, 2, 2, 2, 1, 2, 2, 2 },
    { 1, 2, 2, 2, 2, 1, 2, 2, 2, 2, 1, 2, 2, 2, 2, 2 },
    { 1, 2, 2, 2, 2, 2, 2, 2, 1, 2, 2, 2, 2, 2, 2, 2 },
    { 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2 }
};
signed char _animOffset8[][8] = { { 252, 252, 252, 252, 252, 252, 252, 253 },
    { 252, 252, 252, 252, 253, 252, 252, 253 },
    { 252, 252, 253, 252, 252, 253, 252, 253 },
    { 252, 252, 253, 252, 253, 252, 253, 253 },
    { 252, 253, 252, 253, 253, 252, 253, 253 },
    { 252, 253, 253, 252, 253, 253, 253, 253 },
    { 252, 253, 253, 253, 253, 253, 253, 253 },
    { 252, 253, 253, 253, 253, 253, 253, 254 },
    { 253, 253, 253, 253, 253, 253, 253, 254 },
    { 253, 253, 253, 253, 254, 253, 253, 254 },
    { 253, 253, 254, 253, 253, 254, 253, 254 },
    { 253, 253, 254, 253, 254, 253, 254, 254 },
    { 253, 254, 253, 254, 254, 253, 254, 254 },
    { 253, 254, 254, 253, 254, 254, 254, 254 },
    { 253, 254, 254, 254, 254, 254, 254, 254 },
    { 253, 254, 254, 254, 254, 254, 254, 255 },
    { 254, 254, 254, 254, 254, 254, 254, 255 },
    { 254, 254, 254, 254, 255, 254, 254, 255 },
    { 254, 254, 255, 254, 254, 255, 254, 255 },
    { 254, 254, 255, 254, 255, 254, 255, 255 },
    { 254, 255, 254, 255, 255, 254, 255, 255 },
    { 254, 255, 255, 254, 255, 255, 255, 255 },
    { 254, 255, 255, 255, 255, 255, 255, 255 }, { 254, 255, 255, 255, 255, 255, 255, 0 },
    { 255, 255, 255, 255, 255, 255, 255, 0 }, { 255, 255, 255, 255, 0, 255, 255, 0 },
    { 255, 255, 0, 255, 255, 0, 255, 0 }, { 255, 255, 0, 255, 0, 255, 0, 0 },
    { 255, 0, 255, 0, 0, 255, 0, 0 }, { 255, 0, 0, 255, 0, 0, 0, 0 },
    { 255, 0, 0, 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0, 0, 0, 1 },
    { 0, 0, 0, 1, 0, 0, 0, 1 }, { 0, 0, 1, 0, 0, 1, 0, 1 }, { 0, 1, 0, 1, 0, 1, 0, 1 },
    { 0, 1, 0, 1, 1, 0, 1, 1 }, { 0, 1, 1, 1, 0, 1, 1, 1 }, { 0, 1, 1, 1, 1, 1, 1, 1 },
    { 1, 1, 1, 1, 1, 1, 1, 1 }, { 1, 1, 1, 1, 1, 1, 1, 2 }, { 1, 1, 1, 2, 1, 1, 1, 2 },
    { 1, 1, 2, 1, 1, 2, 1, 2 }, { 1, 2, 1, 2, 1, 2, 1, 2 }, { 1, 2, 1, 2, 2, 1, 2, 2 },
    { 1, 2, 2, 2, 1, 2, 2, 2 }, { 1, 2, 2, 2, 2, 2, 2, 2 }, { 2, 2, 2, 2, 2, 2, 2, 2 },
    { 2, 2, 2, 2, 2, 2, 2, 3 }, { 2, 2, 2, 3, 2, 2, 2, 3 }, { 2, 2, 3, 2, 2, 3, 2, 3 },
    { 2, 3, 2, 3, 2, 3, 2, 3 }, { 2, 3, 2, 3, 3, 2, 3, 3 }, { 2, 3, 3, 3, 2, 3, 3, 3 },
    { 2, 3, 3, 3, 3, 3, 3, 3 }, { 3, 3, 3, 3, 3, 3, 3, 3 }, { 3, 3, 3, 3, 3, 3, 3, 4 },
    { 3, 3, 3, 4, 3, 3, 3, 4 }, { 3, 3, 4, 3, 3, 4, 3, 4 }, { 3, 4, 3, 4, 3, 4, 3, 4 },
    { 3, 4, 3, 4, 4, 3, 4, 4 }, { 3, 4, 4, 4, 3, 4, 4, 4 }, { 3, 4, 4, 4, 4, 4, 4, 4 } };
signed char _animOffset4[][4] = { { 248, 248, 248, 249 }, { 248, 248, 249, 249 },
    { 248, 249, 249, 249 }, { 248, 249, 249, 250 }, { 249, 249, 249, 250 },
    { 249, 249, 250, 250 }, { 249, 250, 250, 250 }, { 249, 250, 250, 251 },
    { 250, 250, 250, 251 }, { 250, 250, 251, 251 }, { 250, 251, 251, 251 },
    { 250, 251, 251, 252 }, { 251, 251, 251, 252 }, { 251, 251, 252, 252 },
    { 251, 252, 252, 252 }, { 251, 252, 252, 253 }, { 252, 252, 252, 253 },
    { 252, 252, 253, 253 }, { 252, 253, 253, 253 }, { 252, 253, 253, 254 },
    { 253, 253, 253, 254 }, { 253, 253, 254, 254 }, { 253, 254, 254, 254 },
    { 253, 254, 254, 255 }, { 254, 254, 254, 255 }, { 254, 254, 255, 255 },
    { 254, 255, 255, 255 }, { 254, 255, 255, 0 }, { 255, 255, 255, 0 },
    { 255, 255, 0, 0 }, { 255, 0, 0, 0 }, { 0, 0, 0, 0 }, { 0, 0, 0, 1 }, { 0, 1, 0, 1 },
    { 0, 1, 1, 1 }, { 1, 1, 1, 1 }, { 1, 1, 1, 2 }, { 1, 2, 1, 2 }, { 1, 2, 2, 2 },
    { 2, 2, 2, 2 }, { 2, 2, 2, 3 }, { 2, 3, 2, 3 }, { 2, 3, 3, 3 }, { 3, 3, 3, 3 },
    { 3, 3, 3, 4 }, { 3, 4, 3, 4 }, { 3, 4, 4, 4 }, { 4, 4, 4, 4 }, { 4, 4, 4, 5 },
    { 4, 5, 4, 5 }, { 4, 5, 5, 5 }, { 5, 5, 5, 5 }, { 5, 5, 5, 6 }, { 5, 6, 5, 6 },
    { 5, 6, 6, 6 }, { 6, 6, 6, 6 }, { 6, 6, 6, 7 }, { 6, 7, 6, 7 }, { 6, 7, 7, 7 },
    { 7, 7, 7, 7 }, { 7, 7, 7, 8 }, { 7, 8, 7, 8 }, { 7, 8, 8, 8 } };
signed char _animOffset2[][2] = { { 240, 241 }, { 240, 242 }, { 241, 242 }, { 241, 243 },
    { 242, 243 }, { 242, 244 }, { 243, 244 }, { 243, 245 }, { 244, 245 }, { 244, 246 },
    { 245, 246 }, { 245, 247 }, { 246, 247 }, { 246, 248 }, { 247, 248 }, { 247, 249 },
    { 248, 249 }, { 248, 250 }, { 249, 250 }, { 249, 251 }, { 250, 251 }, { 250, 252 },
    { 251, 252 }, { 251, 253 }, { 252, 253 }, { 252, 254 }, { 253, 254 }, { 253, 255 },
    { 254, 255 }, { 254, 0 }, { 255, 0 }, { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 2 },
    { 2, 2 }, { 2, 3 }, { 3, 3 }, { 3, 4 }, { 4, 4 }, { 4, 5 }, { 5, 5 }, { 5, 6 },
    { 6, 6 }, { 6, 7 }, { 7, 7 }, { 7, 8 }, { 8, 8 }, { 8, 9 }, { 9, 9 }, { 9, 10 },
    { 10, 10 }, { 10, 11 }, { 11, 11 }, { 11, 12 }, { 12, 12 }, { 12, 13 }, { 13, 13 },
    { 13, 14 }, { 14, 14 }, { 14, 15 }, { 15, 15 }, { 15, 16 } };

/*
#pragma vsstring(start)
vs_action_t vs_main_actions[] = { { .id = 0,
                                    .effect = 0,
                                    .unk2_0 = 0,
                                    .type = 0,
                                    .target = 0,
                                    .cost = 0,
                                    .rangeX = 0,
                                    .rangeY = 0,
                                    .rangeZ = 0,
                                    .shape = 0,
                                    .angle = 0,
                                    .aoe = 0,
                                    .flags = 0,
                                    .unk10 = 0,
                                    .hitParams = { { .effect = 0,
                                                       .prerequisiteFunction = 0,
                                                       .hitFunction = 0,
                                                       .statCalculator = 0,
                                                       .statFactor = 0,
                                                       .type = 0,
                                                       .affinity = 0 },
                                        { .effect = 0,
                                            .prerequisiteFunction = 0,
                                            .hitFunction = 0,
                                            .statCalculator = 0,
                                            .statFactor = 0,
                                            .type = 0,
                                            .affinity = 0 } },
                                    .name = "untitled\000000000000000000" },
    { .id = 1,
        .effect = 1,
        .unk2_0 = 0,
        .type = 6,
        .target = 14,
        .cost = 255,
        .rangeX = 255,
        .rangeY = 255,
        .rangeZ = 255,
        .shape = 1,
        .angle = 31,
        .aoe = 0,
        .flags = 2152780031u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Normal\000d\000000000000000000" },
    { .id = 2,
        .effect = 1,
        .unk2_0 = 0,
        .type = 5,
        .target = 7,
        .cost = 0,
        .rangeX = 255,
        .rangeY = 255,
        .rangeZ = 255,
        .shape = 1,
        .angle = 31,
        .aoe = 1536,
        .flags = 2689646847u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 2,
                           .type = 1,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Pincer\000d\000000000000000000" },
    { .id = 3,
        .effect = 1,
        .unk2_0 = 0,
        .type = 5,
        .target = 7,
        .cost = 0,
        .rangeX = 255,
        .rangeY = 255,
        .rangeZ = 255,
        .shape = 1,
        .angle = 31,
        .aoe = 1536,
        .flags = 2689646847u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 1,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Bite\000r\000d\000000000000000000" },
    { .id = 4,
        .effect = 1,
        .unk2_0 = 0,
        .type = 5,
        .target = 7,
        .cost = 0,
        .rangeX = 255,
        .rangeY = 255,
        .rangeZ = 255,
        .shape = 1,
        .angle = 31,
        .aoe = 2048,
        .flags = 2689646847u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 2,
                           .type = 1,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Bite\000r\000d\000000000000000000" },
    { .id = 5,
        .effect = 1,
        .unk2_0 = 0,
        .type = 5,
        .target = 7,
        .cost = 0,
        .rangeX = 255,
        .rangeY = 255,
        .rangeZ = 255,
        .shape = 1,
        .angle = 31,
        .aoe = 2048,
        .flags = 2684403967u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 2,
                           .type = 1,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Bite\000r\000d\000000000000000000" },
    { .id = 6,
        .effect = 6,
        .unk2_0 = 0,
        .type = 7,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415951872u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 12,
                           .statFactor = 5,
                           .type = 1,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Death|>6|Vapor\00000000000000" },
    { .id = 7,
        .effect = 7,
        .unk2_0 = 0,
        .type = 7,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415951872u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 12,
                           .statFactor = 5,
                           .type = 1,
                           .affinity = 3 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Eruption\000por\00000000000000" },
    { .id = 8,
        .effect = 8,
        .unk2_0 = 0,
        .type = 7,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415951872u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 12,
                           .statFactor = 5,
                           .type = 1,
                           .affinity = 5 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Freeze\000n\000por\00000000000000" },
    { .id = 9,
        .effect = 9,
        .unk2_0 = 0,
        .type = 7,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415951872u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 12,
                           .statFactor = 5,
                           .type = 1,
                           .affinity = 2 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Gust\000e\000n\000por\00000000000000" },
    { .id = 10,
        .effect = 10,
        .unk2_0 = 0,
        .type = 7,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415951872u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 12,
                           .statFactor = 5,
                           .type = 1,
                           .affinity = 4 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Terra|>6|Thrust\0000000000000" },
    { .id = 11,
        .effect = 11,
        .unk2_0 = 0,
        .type = 7,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415951872u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 12,
                           .statFactor = 5,
                           .type = 1,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Holy|>6|Light\000t\0000000000000" },
    { .id = 12,
        .effect = 12,
        .unk2_0 = 0,
        .type = 7,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415951872u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 12,
                           .statFactor = 5,
                           .type = 1,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Diabolos\000ht\000t\0000000000000" },
    { .id = 13,
        .effect = 13,
        .unk2_0 = 0,
        .type = 7,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415951872u,
        .unk10 = 0,
        .hitParams = { { .effect = 16,
                           .prerequisiteFunction = 23,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Poison|>6|Panel\0000000000000" },
    { .id = 14,
        .effect = 14,
        .unk2_0 = 0,
        .type = 7,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415951872u,
        .unk10 = 0,
        .hitParams = { { .effect = 15,
                           .prerequisiteFunction = 22,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Paralysis|>6|Panel\0000000000" },
    { .id = 15,
        .effect = 0,
        .unk2_0 = 0,
        .type = 0,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268435456,
        .unk10 = 0,
        .hitParams = { { .effect = 0,
                           .prerequisiteFunction = 0,
                           .hitFunction = 0,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "untitled\000|>6|Panel\0000000000" },
    { .id = 16,
        .effect = 0,
        .unk2_0 = 0,
        .type = 0,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268435456,
        .unk10 = 0,
        .hitParams = { { .effect = 0,
                           .prerequisiteFunction = 0,
                           .hitFunction = 0,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "untitled\000|>6|Panel\0000000000" },
    { .id = 17,
        .effect = 17,
        .unk2_0 = 0,
        .type = 7,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415951872u,
        .unk10 = 0,
        .hitParams = { { .effect = 18,
                           .prerequisiteFunction = 25,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Curse|>6|Panel\000nel\0000000000" },
    { .id = 18,
        .effect = 18,
        .unk2_0 = 0,
        .type = 7,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 1476427776u,
        .unk10 = 0,
        .hitParams = { { .effect = 62,
                           .prerequisiteFunction = 5,
                           .hitFunction = 2,
                           .statCalculator = 14,
                           .statFactor = 5,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 66,
                .prerequisiteFunction = 2,
                .hitFunction = 2,
                .statCalculator = 26,
                .statFactor = 0,
                .type = 0,
                .affinity = 6 } },
        .name = "Heal|>6|Panel\000\000nel\0000000000" },
    { .id = 19,
        .effect = 19,
        .unk2_0 = 0,
        .type = 7,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 1375764480u,
        .unk10 = 0,
        .hitParams = { { .effect = 32,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 29,
                .prerequisiteFunction = 2,
                .hitFunction = 2,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Cure|>6|Panel\000\000nel\0000000000" },
    { .id = 20,
        .effect = 20,
        .unk2_0 = 0,
        .type = 0,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268435456,
        .unk10 = 0,
        .hitParams = { { .effect = 0,
                           .prerequisiteFunction = 0,
                           .hitFunction = 0,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "untitled\000el\000\000nel\0000000000" },
    { .id = 21,
        .effect = 21,
        .unk2_0 = 0,
        .type = 7,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268468224,
        .unk10 = 0,
        .hitParams = { { .effect = 38,
                           .prerequisiteFunction = 6,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Trap|>6|Clear\000\000nel\0000000000" },
    { .id = 22,
        .effect = 22,
        .unk2_0 = 0,
        .type = 2,
        .target = 14,
        .cost = 1,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 7,
                           .statCalculator = 4,
                           .statFactor = 7,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Heavy|>6|Shot\000\000nel\0000000000" },
    { .id = 23,
        .effect = 23,
        .unk2_0 = 0,
        .type = 2,
        .target = 14,
        .cost = 2,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268435456,
        .unk10 = 0,
        .hitParams = { { .effect = 62,
                           .prerequisiteFunction = 3,
                           .hitFunction = 7,
                           .statCalculator = 18,
                           .statFactor = 3,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Gain|>6|Life\000\000\000nel\0000000000" },
    { .id = 24,
        .effect = 24,
        .unk2_0 = 0,
        .type = 2,
        .target = 14,
        .cost = 1,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 59,
                           .prerequisiteFunction = 2,
                           .hitFunction = 7,
                           .statCalculator = 4,
                           .statFactor = 3,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Mind|>6|Assault\000el\0000000000" },
    { .id = 25,
        .effect = 25,
        .unk2_0 = 0,
        .type = 2,
        .target = 14,
        .cost = 2,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268435456,
        .unk10 = 0,
        .hitParams = { { .effect = 63,
                           .prerequisiteFunction = 3,
                           .hitFunction = 7,
                           .statCalculator = 18,
                           .statFactor = 3,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Gain|>6|Magic\000t\000el\0000000000" },
    { .id = 26,
        .effect = 26,
        .unk2_0 = 0,
        .type = 2,
        .target = 14,
        .cost = 1,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 7,
                           .statCalculator = 5,
                           .statFactor = 1,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Raging|>6|Ache\000\000el\0000000000" },
    { .id = 27,
        .effect = 27,
        .unk2_0 = 0,
        .type = 2,
        .target = 14,
        .cost = 1,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 59,
                           .prerequisiteFunction = 2,
                           .hitFunction = 7,
                           .statCalculator = 11,
                           .statFactor = 2,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Mind|>6|Ache\000e\000\000el\0000000000" },
    { .id = 28,
        .effect = 28,
        .unk2_0 = 0,
        .type = 2,
        .target = 14,
        .cost = 2,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 7,
                           .statCalculator = 4,
                           .statFactor = 4,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 65,
                .prerequisiteFunction = 3,
                .hitFunction = 2,
                .statCalculator = 18,
                .statFactor = 20,
                .type = 0,
                .affinity = 0 } },
        .name = "Temper\000che\000e\000\000el\0000000000" },
    { .id = 29,
        .effect = 29,
        .unk2_0 = 0,
        .type = 2,
        .target = 14,
        .cost = 2,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 7,
                           .statCalculator = 6,
                           .statFactor = 10,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 58,
                .prerequisiteFunction = 3,
                .hitFunction = 2,
                .statCalculator = 6,
                .statFactor = 3,
                .type = 0,
                .affinity = 0 } },
        .name = "Crimson|>6|Pain\000el\0000000000" },
    { .id = 30,
        .effect = 30,
        .unk2_0 = 0,
        .type = 2,
        .target = 14,
        .cost = 1,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 7,
                           .statCalculator = 4,
                           .statFactor = 1,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 64,
                .prerequisiteFunction = 3,
                .hitFunction = 2,
                .statCalculator = 4,
                .statFactor = 10,
                .type = 0,
                .affinity = 0 } },
        .name = "Instill\0006Pain\000el\0000000000" },
    { .id = 31,
        .effect = 31,
        .unk2_0 = 0,
        .type = 2,
        .target = 14,
        .cost = 3,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 7,
                           .statCalculator = 8,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 60,
                .prerequisiteFunction = 3,
                .hitFunction = 2,
                .statCalculator = 1,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Phantom|>6|Pain\000el\0000000000" },
    { .id = 32,
        .effect = 32,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 3,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 15,
                           .prerequisiteFunction = 22,
                           .hitFunction = 7,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Paralysis|>6|Pulse\0000000000" },
    { .id = 33,
        .effect = 0,
        .unk2_0 = 0,
        .type = 0,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268435456,
        .unk10 = 0,
        .hitParams = { { .effect = 0,
                           .prerequisiteFunction = 0,
                           .hitFunction = 0,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "untitled\000|>6|Pulse\0000000000" },
    { .id = 34,
        .effect = 34,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 3,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 17,
                           .prerequisiteFunction = 24,
                           .hitFunction = 7,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Numbing|>6|Claw\000se\0000000000" },
    { .id = 35,
        .effect = 35,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 3,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 11,
                           .prerequisiteFunction = 19,
                           .hitFunction = 7,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Dulling|>6|Impact\000\0000000000" },
    { .id = 36,
        .effect = 0,
        .unk2_0 = 0,
        .type = 0,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268435456,
        .unk10 = 0,
        .hitParams = { { .effect = 0,
                           .prerequisiteFunction = 0,
                           .hitFunction = 0,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "untitled\000Impact\000\0000000000" },
    { .id = 37,
        .effect = 37,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 3,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 16,
                           .prerequisiteFunction = 23,
                           .hitFunction = 7,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Snake|>6|Venom\000ct\000\0000000000" },
    { .id = 38,
        .effect = 0,
        .unk2_0 = 0,
        .type = 0,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268435456,
        .unk10 = 0,
        .hitParams = { { .effect = 0,
                           .prerequisiteFunction = 0,
                           .hitFunction = 0,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "untitled\000nom\000ct\000\0000000000" },
    { .id = 39,
        .effect = 0,
        .unk2_0 = 0,
        .type = 0,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268435456,
        .unk10 = 0,
        .hitParams = { { .effect = 0,
                           .prerequisiteFunction = 0,
                           .hitFunction = 0,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "untitled\000nom\000ct\000\0000000000" },
    { .id = 40,
        .effect = 40,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 1,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 1375735808u,
        .unk10 = 0,
        .hitParams = { { .effect = 27,
                           .prerequisiteFunction = 3,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 30,
                .prerequisiteFunction = 3,
                .hitFunction = 2,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Ward\000led\000nom\000ct\000\0000000000" },
    { .id = 41,
        .effect = 41,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 6,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268439552,
        .unk10 = 0,
        .hitParams = { { .effect = 63,
                           .prerequisiteFunction = 3,
                           .hitFunction = 2,
                           .statCalculator = 21,
                           .statFactor = 5,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Siphon|>6|Soul\000ct\000\0000000000" },
    { .id = 42,
        .effect = 42,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 2,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415923200u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 9,
                           .statFactor = 4,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Reflect|>6|Magic\000\000\0000000000" },
    { .id = 43,
        .effect = 43,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 2,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415923200u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 10,
                           .statFactor = 4,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Reflect|>6|Damage\000\0000000000" },
    { .id = 44,
        .effect = 44,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 4,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268439552,
        .unk10 = 0,
        .hitParams = { { .effect = 40,
                           .prerequisiteFunction = 3,
                           .hitFunction = 2,
                           .statCalculator = 19,
                           .statFactor = 2,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Absorb|>6|Magic\000e\000\0000000000" },
    { .id = 45,
        .effect = 45,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 4,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268439552,
        .unk10 = 0,
        .hitParams = { { .effect = 41,
                           .prerequisiteFunction = 3,
                           .hitFunction = 2,
                           .statCalculator = 20,
                           .statFactor = 2,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Absorb|>6|Damage\000\000\0000000000" },
    { .id = 46,
        .effect = 46,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 4,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268439552,
        .unk10 = 0,
        .hitParams = { { .effect = 42,
                           .prerequisiteFunction = 3,
                           .hitFunction = 2,
                           .statCalculator = 22,
                           .statFactor = 5,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Impact|>6|Guard\000\000\000\0000000000" },
    { .id = 47,
        .effect = 47,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 4,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268439552,
        .unk10 = 0,
        .hitParams = { { .effect = 43,
                           .prerequisiteFunction = 3,
                           .hitFunction = 2,
                           .statCalculator = 22,
                           .statFactor = 5,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Windbreak\000ard\000\000\000\0000000000" },
    { .id = 48,
        .effect = 48,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 4,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268439552,
        .unk10 = 0,
        .hitParams = { { .effect = 44,
                           .prerequisiteFunction = 3,
                           .hitFunction = 2,
                           .statCalculator = 22,
                           .statFactor = 5,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Fireproof\000ard\000\000\000\0000000000" },
    { .id = 49,
        .effect = 49,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 4,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268439552,
        .unk10 = 0,
        .hitParams = { { .effect = 45,
                           .prerequisiteFunction = 3,
                           .hitFunction = 2,
                           .statCalculator = 22,
                           .statFactor = 5,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Terra|>6|Ward\000d\000\000\000\0000000000" },
    { .id = 50,
        .effect = 50,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 4,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268439552,
        .unk10 = 0,
        .hitParams = { { .effect = 46,
                           .prerequisiteFunction = 3,
                           .hitFunction = 2,
                           .statCalculator = 22,
                           .statFactor = 5,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Aqua|>6|Ward\000\000d\000\000\000\0000000000" },
    { .id = 51,
        .effect = 51,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 4,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268439552,
        .unk10 = 0,
        .hitParams = { { .effect = 47,
                           .prerequisiteFunction = 3,
                           .hitFunction = 2,
                           .statCalculator = 22,
                           .statFactor = 5,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Shadow|>6|Guard\000\000\000\0000000000" },
    { .id = 52,
        .effect = 52,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 4,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268439552,
        .unk10 = 0,
        .hitParams = { { .effect = 48,
                           .prerequisiteFunction = 3,
                           .hitFunction = 2,
                           .statCalculator = 22,
                           .statFactor = 5,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Demonscale\000rd\000\000\000\0000000000" },
    { .id = 53,
        .effect = 53,
        .unk2_0 = 0,
        .type = 2,
        .target = 0,
        .cost = 6,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268439552,
        .unk10 = 0,
        .hitParams = { { .effect = 49,
                           .prerequisiteFunction = 3,
                           .hitFunction = 2,
                           .statCalculator = 23,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 61,
                .prerequisiteFunction = 3,
                .hitFunction = 2,
                .statCalculator = 1,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Phantom|>6|Shield\000\0000000000" },
    { .id = 54,
        .effect = 1,
        .unk2_0 = 1,
        .type = 1,
        .target = 3,
        .cost = 7,
        .rangeX = 15,
        .rangeY = 14,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415923200u,
        .unk10 = 0,
        .hitParams = { { .effect = 1,
                           .prerequisiteFunction = 9,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Degenerate\000ield\000\0000000000" },
    { .id = 55,
        .effect = 2,
        .unk2_0 = 1,
        .type = 1,
        .target = 3,
        .cost = 7,
        .rangeX = 15,
        .rangeY = 14,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415923200u,
        .unk10 = 0,
        .hitParams = { { .effect = 2,
                           .prerequisiteFunction = 10,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Psychodrain\000eld\000\0000000000" },
    { .id = 56,
        .effect = 3,
        .unk2_0 = 1,
        .type = 1,
        .target = 3,
        .cost = 7,
        .rangeX = 15,
        .rangeY = 14,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415923200u,
        .unk10 = 0,
        .hitParams = { { .effect = 3,
                           .prerequisiteFunction = 11,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Leadbones\000n\000eld\000\0000000000" },
    { .id = 57,
        .effect = 4,
        .unk2_0 = 1,
        .type = 1,
        .target = 3,
        .cost = 7,
        .rangeX = 15,
        .rangeY = 14,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415923200u,
        .unk10 = 0,
        .hitParams = { { .effect = 4,
                           .prerequisiteFunction = 12,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Tarnish\000s\000n\000eld\000\0000000000" },
    { .id = 58,
        .effect = 5,
        .unk2_0 = 1,
        .type = 1,
        .target = 3,
        .cost = 5,
        .rangeX = 8,
        .rangeY = 20,
        .rangeZ = 8,
        .shape = 3,
        .angle = 24,
        .aoe = 0,
        .flags = 268439552,
        .unk10 = 0,
        .hitParams = { { .effect = 14,
                           .prerequisiteFunction = 34,
                           .hitFunction = 6,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Analyze\000s\000n\000eld\000\0000000000" },
    { .id = 59,
        .effect = 6,
        .unk2_0 = 1,
        .type = 0,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 0,
                           .prerequisiteFunction = 0,
                           .hitFunction = 0,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "untitled\000\000n\000eld\000\0000000000" },
    { .id = 60,
        .effect = 7,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 12,
        .rangeX = 15,
        .rangeY = 14,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1358958592u,
        .unk10 = 0,
        .hitParams = { { .effect = 6,
                           .prerequisiteFunction = 14,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Herakles\000\000n\000eld\000\0000000000" },
    { .id = 61,
        .effect = 8,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 12,
        .rangeX = 15,
        .rangeY = 14,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1358958592u,
        .unk10 = 0,
        .hitParams = { { .effect = 7,
                           .prerequisiteFunction = 15,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Enlighten\000n\000eld\000\0000000000" },
    { .id = 62,
        .effect = 9,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 12,
        .rangeX = 15,
        .rangeY = 14,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1358958592u,
        .unk10 = 0,
        .hitParams = { { .effect = 8,
                           .prerequisiteFunction = 16,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Invigorate\000\000eld\000\0000000000" },
    { .id = 63,
        .effect = 10,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 15,
        .rangeX = 15,
        .rangeY = 14,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1358958592u,
        .unk10 = 0,
        .hitParams = { { .effect = 9,
                           .prerequisiteFunction = 17,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Prostasia\000\000\000eld\000\0000000000" },
    { .id = 64,
        .effect = 11,
        .unk2_0 = 1,
        .type = 0,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268435456,
        .unk10 = 0,
        .hitParams = { { .effect = 0,
                           .prerequisiteFunction = 0,
                           .hitFunction = 0,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "untitled\000\000\000\000eld\000\0000000000" },
    { .id = 65,
        .effect = 43,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 5,
        .rangeX = 32,
        .rangeY = 20,
        .rangeZ = 32,
        .shape = 2,
        .angle = 0,
        .aoe = 0,
        .flags = 1358958592u,
        .unk10 = 0,
        .hitParams = { { .effect = 62,
                           .prerequisiteFunction = 5,
                           .hitFunction = 2,
                           .statCalculator = 13,
                           .statFactor = 5,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 58,
                .prerequisiteFunction = 4,
                .hitFunction = 5,
                .statCalculator = 3,
                .statFactor = 0,
                .type = 0,
                .affinity = 6 } },
        .name = "Heal\000led\000\000\000\000eld\000\0000000000" },
    { .id = 66,
        .effect = 15,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 10,
        .rangeX = 7,
        .rangeY = 4,
        .rangeZ = 7,
        .shape = 2,
        .angle = 0,
        .aoe = 0,
        .flags = 270536704,
        .unk10 = 0,
        .hitParams = { { .effect = 19,
                           .prerequisiteFunction = 26,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 2 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Luft|>6|Fusion\000ld\000\0000000000" },
    { .id = 67,
        .effect = 14,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 10,
        .rangeX = 7,
        .rangeY = 4,
        .rangeZ = 7,
        .shape = 2,
        .angle = 0,
        .aoe = 0,
        .flags = 270536704,
        .unk10 = 0,
        .hitParams = { { .effect = 20,
                           .prerequisiteFunction = 27,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 3 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Spark|>6|Fusion\000d\000\0000000000" },
    { .id = 68,
        .effect = 13,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 10,
        .rangeX = 7,
        .rangeY = 4,
        .rangeZ = 7,
        .shape = 2,
        .angle = 0,
        .aoe = 0,
        .flags = 270536704,
        .unk10 = 0,
        .hitParams = { { .effect = 21,
                           .prerequisiteFunction = 28,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 4 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Soil|>6|Fusion\000\000d\000\0000000000" },
    { .id = 69,
        .effect = 16,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 10,
        .rangeX = 7,
        .rangeY = 4,
        .rangeZ = 7,
        .shape = 2,
        .angle = 0,
        .aoe = 0,
        .flags = 270536704,
        .unk10 = 0,
        .hitParams = { { .effect = 22,
                           .prerequisiteFunction = 29,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 5 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Frost|>6|Fusion\000d\000\0000000000" },
    { .id = 70,
        .effect = 19,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 9,
        .rangeX = 7,
        .rangeY = 4,
        .rangeZ = 7,
        .shape = 2,
        .angle = 0,
        .aoe = 0,
        .flags = 270536704,
        .unk10 = 0,
        .hitParams = { { .effect = 23,
                           .prerequisiteFunction = 30,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 2 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Aero|>6|Guard\000n\000d\000\0000000000" },
    { .id = 71,
        .effect = 18,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 9,
        .rangeX = 7,
        .rangeY = 4,
        .rangeZ = 7,
        .shape = 2,
        .angle = 0,
        .aoe = 0,
        .flags = 270536704,
        .unk10 = 0,
        .hitParams = { { .effect = 24,
                           .prerequisiteFunction = 31,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 3 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Pyro|>6|Guard\000n\000d\000\0000000000" },
    { .id = 72,
        .effect = 17,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 9,
        .rangeX = 7,
        .rangeY = 4,
        .rangeZ = 7,
        .shape = 2,
        .angle = 0,
        .aoe = 0,
        .flags = 270536704,
        .unk10 = 0,
        .hitParams = { { .effect = 25,
                           .prerequisiteFunction = 32,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 4 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Terra|>6|Guard\000\000d\000\0000000000" },
    { .id = 73,
        .effect = 20,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 9,
        .rangeX = 7,
        .rangeY = 4,
        .rangeZ = 7,
        .shape = 2,
        .angle = 0,
        .aoe = 0,
        .flags = 270536704,
        .unk10 = 0,
        .hitParams = { { .effect = 26,
                           .prerequisiteFunction = 33,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 5 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Aqua|>6|Guard\000\000\000d\000\0000000000" },
    { .id = 74,
        .effect = 50,
        .unk2_0 = 1,
        .type = 1,
        .target = 7,
        .cost = 28,
        .rangeX = 18,
        .rangeY = 15,
        .rangeZ = 18,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2151694336u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 4,
                           .type = 1,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Dark|>6|Chant\000\000\000d\000\0000000000" },
    { .id = 75,
        .effect = 22,
        .unk2_0 = 1,
        .type = 1,
        .target = 3,
        .cost = 7,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415923200u,
        .unk10 = 0,
        .hitParams = { { .effect = 11,
                           .prerequisiteFunction = 19,
                           .hitFunction = 5,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Silence\000ant\000\000\000d\000\0000000000" },
    { .id = 76,
        .effect = 23,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 21,
        .rangeX = 7,
        .rangeY = 7,
        .rangeZ = 7,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 268439552,
        .unk10 = 0,
        .hitParams = { { .effect = 12,
                           .prerequisiteFunction = 20,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Magic|>6|Ward\000\000\000d\000\0000000000" },
    { .id = 77,
        .effect = 24,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 20,
        .rangeX = 7,
        .rangeY = 7,
        .rangeZ = 7,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1358958592u,
        .unk10 = 0,
        .hitParams = { { .effect = 13,
                           .prerequisiteFunction = 21,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Surging|>6|Balm\000d\000\0000000000" },
    { .id = 78,
        .effect = 45,
        .unk2_0 = 1,
        .type = 1,
        .target = 7,
        .cost = 25,
        .rangeX = 18,
        .rangeY = 15,
        .rangeZ = 18,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2151694336u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 4,
                           .type = 1,
                           .affinity = 2 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Lightning|>6|Bolt\000\0000000000" },
    { .id = 79,
        .effect = 26,
        .unk2_0 = 1,
        .type = 1,
        .target = 9,
        .cost = 3,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 268447744,
        .unk10 = 0,
        .hitParams = { { .effect = 36,
                           .prerequisiteFunction = 7,
                           .hitFunction = 0,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Fixate\000ng|>6|Bolt\000\0000000000" },
    { .id = 80,
        .effect = 27,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 10,
        .rangeX = 12,
        .rangeY = 12,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 268439552,
        .unk10 = 0,
        .hitParams = { { .effect = 31,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Dispel\000ng|>6|Bolt\000\0000000000" },
    { .id = 81,
        .effect = 46,
        .unk2_0 = 1,
        .type = 1,
        .target = 7,
        .cost = 25,
        .rangeX = 18,
        .rangeY = 15,
        .rangeZ = 18,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2151694336u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 4,
                           .type = 1,
                           .affinity = 3 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Fireball\000|>6|Bolt\000\0000000000" },
    { .id = 82,
        .effect = 29,
        .unk2_0 = 1,
        .type = 1,
        .target = 3,
        .cost = 7,
        .rangeX = 12,
        .rangeY = 9,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415923200u,
        .unk10 = 0,
        .hitParams = { { .effect = 15,
                           .prerequisiteFunction = 22,
                           .hitFunction = 5,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Stun|>6|Cloud\000olt\000\0000000000" },
    { .id = 83,
        .effect = 30,
        .unk2_0 = 1,
        .type = 1,
        .target = 3,
        .cost = 11,
        .rangeX = 12,
        .rangeY = 9,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415923200u,
        .unk10 = 0,
        .hitParams = { { .effect = 16,
                           .prerequisiteFunction = 23,
                           .hitFunction = 5,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Poison|>6|Mist\000lt\000\0000000000" },
    { .id = 84,
        .effect = 47,
        .unk2_0 = 1,
        .type = 1,
        .target = 7,
        .cost = 25,
        .rangeX = 18,
        .rangeY = 15,
        .rangeZ = 18,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2151694336u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 4,
                           .type = 1,
                           .affinity = 4 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Vulcan|>6|Lance\000t\000\0000000000" },
    { .id = 85,
        .effect = 32,
        .unk2_0 = 1,
        .type = 1,
        .target = 3,
        .cost = 17,
        .rangeX = 11,
        .rangeY = 8,
        .rangeZ = 11,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415923200u,
        .unk10 = 0,
        .hitParams = { { .effect = 18,
                           .prerequisiteFunction = 25,
                           .hitFunction = 5,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Curse\000|>6|Lance\000t\000\0000000000" },
    { .id = 86,
        .effect = 48,
        .unk2_0 = 1,
        .type = 1,
        .target = 7,
        .cost = 25,
        .rangeX = 18,
        .rangeY = 15,
        .rangeZ = 18,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2151694336u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 4,
                           .type = 1,
                           .affinity = 5 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Aqua|>6|Blast\000e\000t\000\0000000000" },
    { .id = 87,
        .effect = 34,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 3,
        .rangeX = 12,
        .rangeY = 12,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1375735808u,
        .unk10 = 0,
        .hitParams = { { .effect = 27,
                           .prerequisiteFunction = 5,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Restoration\000e\000t\000\0000000000" },
    { .id = 88,
        .effect = 35,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 3,
        .rangeX = 12,
        .rangeY = 12,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1375735808u,
        .unk10 = 0,
        .hitParams = { { .effect = 28,
                           .prerequisiteFunction = 5,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Antidote\000on\000e\000t\000\0000000000" },
    { .id = 89,
        .effect = 36,
        .unk2_0 = 1,
        .type = 0,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268435456,
        .unk10 = 0,
        .hitParams = { { .effect = 0,
                           .prerequisiteFunction = 0,
                           .hitFunction = 0,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "untitled\000on\000e\000t\000\0000000000" },
    { .id = 90,
        .effect = 37,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 17,
        .rangeX = 12,
        .rangeY = 12,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1375735808u,
        .unk10 = 0,
        .hitParams = { { .effect = 29,
                           .prerequisiteFunction = 5,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Blessing\000on\000e\000t\000\0000000000" },
    { .id = 91,
        .effect = 38,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 15,
        .rangeX = 12,
        .rangeY = 12,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1375735808u,
        .unk10 = 0,
        .hitParams = { { .effect = 32,
                           .prerequisiteFunction = 5,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Clearance\000n\000e\000t\000\0000000000" },
    { .id = 92,
        .effect = 39,
        .unk2_0 = 1,
        .type = 1,
        .target = 10,
        .cost = 3,
        .rangeX = 7,
        .rangeY = 8,
        .rangeZ = 5,
        .shape = 3,
        .angle = 24,
        .aoe = 0,
        .flags = 268439552,
        .unk10 = 0,
        .hitParams = { { .effect = 39,
                           .prerequisiteFunction = 8,
                           .hitFunction = 6,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Unlock\000ce\000n\000e\000t\000\0000000000" },
    { .id = 93,
        .effect = 40,
        .unk2_0 = 1,
        .type = 1,
        .target = 13,
        .cost = 6,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 268447744,
        .unk10 = 0,
        .hitParams = { { .effect = 33,
                           .prerequisiteFunction = 6,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Eureka\000ce\000n\000e\000t\000\0000000000" },
    { .id = 94,
        .effect = 41,
        .unk2_0 = 1,
        .type = 1,
        .target = 7,
        .cost = 12,
        .rangeX = 20,
        .rangeY = 20,
        .rangeZ = 20,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415923200u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 5,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 7 },
            { .effect = 62,
                .prerequisiteFunction = 3,
                .hitFunction = 1,
                .statCalculator = 1,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Drain|>6|Heart\000\000t\000\0000000000" },
    { .id = 95,
        .effect = 42,
        .unk2_0 = 1,
        .type = 1,
        .target = 3,
        .cost = 2,
        .rangeX = 14,
        .rangeY = 14,
        .rangeZ = 14,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415923200u,
        .unk10 = 0,
        .hitParams = { { .effect = 59,
                           .prerequisiteFunction = 36,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 7 },
            { .effect = 63,
                .prerequisiteFunction = 3,
                .hitFunction = 1,
                .statCalculator = 1,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Drain|>6|Mind\000\000\000t\000\0000000000" },
    { .id = 96,
        .effect = 43,
        .unk2_0 = 1,
        .type = 1,
        .target = 1,
        .cost = 5,
        .rangeX = 12,
        .rangeY = 12,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1476399104u,
        .unk10 = 0,
        .hitParams = { { .effect = 62,
                           .prerequisiteFunction = 5,
                           .hitFunction = 2,
                           .statCalculator = 13,
                           .statFactor = 5,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 58,
                .prerequisiteFunction = 4,
                .hitFunction = 5,
                .statCalculator = 3,
                .statFactor = 0,
                .type = 0,
                .affinity = 6 } },
        .name = "Heal\000|>6|Mind\000\000\000t\000\0000000000" },
    { .id = 97,
        .effect = 44,
        .unk2_0 = 1,
        .type = 1,
        .target = 7,
        .cost = 25,
        .rangeX = 18,
        .rangeY = 15,
        .rangeZ = 18,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 4,
                           .type = 1,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Solid|>6|Shock\000\000t\000\0000000000" },
    { .id = 98,
        .effect = 45,
        .unk2_0 = 1,
        .type = 1,
        .target = 7,
        .cost = 25,
        .rangeX = 18,
        .rangeY = 15,
        .rangeZ = 18,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 4,
                           .type = 1,
                           .affinity = 2 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Lightning|>6|Bolt\000\0000000000" },
    { .id = 99,
        .effect = 46,
        .unk2_0 = 1,
        .type = 1,
        .target = 7,
        .cost = 25,
        .rangeX = 18,
        .rangeY = 15,
        .rangeZ = 18,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 4,
                           .type = 1,
                           .affinity = 3 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Fireball\000|>6|Bolt\000\0000000000" },
    { .id = 100,
        .effect = 47,
        .unk2_0 = 1,
        .type = 1,
        .target = 7,
        .cost = 25,
        .rangeX = 18,
        .rangeY = 15,
        .rangeZ = 18,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 4,
                           .type = 1,
                           .affinity = 4 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Vulcan|>6|Lance\000t\000\0000000000" },
    { .id = 101,
        .effect = 48,
        .unk2_0 = 1,
        .type = 1,
        .target = 7,
        .cost = 25,
        .rangeX = 18,
        .rangeY = 15,
        .rangeZ = 18,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 4,
                           .type = 1,
                           .affinity = 5 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Aqua|>6|Blast\000e\000t\000\0000000000" },
    { .id = 102,
        .effect = 49,
        .unk2_0 = 1,
        .type = 1,
        .target = 7,
        .cost = 28,
        .rangeX = 18,
        .rangeY = 15,
        .rangeZ = 18,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 4,
                           .type = 1,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Spirit|>6|Surge\000t\000\0000000000" },
    { .id = 103,
        .effect = 50,
        .unk2_0 = 1,
        .type = 1,
        .target = 7,
        .cost = 28,
        .rangeX = 18,
        .rangeY = 15,
        .rangeZ = 18,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 4,
                           .type = 1,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Dark|>6|Chant\000e\000t\000\0000000000" },
    { .id = 104,
        .effect = 51,
        .unk2_0 = 1,
        .type = 1,
        .target = 4,
        .cost = 22,
        .rangeX = 14,
        .rangeY = 6,
        .rangeZ = 14,
        .shape = 2,
        .angle = 0,
        .aoe = 33818116,
        .flags = 2415923200u,
        .unk10 = 0,
        .hitParams = { { .effect = 34,
                           .prerequisiteFunction = 35,
                           .hitFunction = 4,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Exorcism\000nt\000e\000t\000\0000000000" },
    { .id = 105,
        .effect = 52,
        .unk2_0 = 1,
        .type = 1,
        .target = 4,
        .cost = 25,
        .rangeX = 14,
        .rangeY = 6,
        .rangeZ = 14,
        .shape = 2,
        .angle = 0,
        .aoe = 33818116,
        .flags = 2415923200u,
        .unk10 = 0,
        .hitParams = { { .effect = 34,
                           .prerequisiteFunction = 36,
                           .hitFunction = 4,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Banish\000m\000nt\000e\000t\000\0000000000" },
    { .id = 106,
        .effect = 53,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 36,
        .rangeX = 15,
        .rangeY = 15,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 16908802,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 1,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Explosion|>6|Lv.1\000t\000\0000000000" },
    { .id = 107,
        .effect = 54,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 44,
        .rangeX = 14,
        .rangeY = 14,
        .rangeZ = 14,
        .shape = 1,
        .angle = 0,
        .aoe = 17040388,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Explosion|>6|Lv.2\000t\000\0000000000" },
    { .id = 108,
        .effect = 55,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 52,
        .rangeX = 13,
        .rangeY = 13,
        .rangeZ = 13,
        .shape = 1,
        .angle = 0,
        .aoe = 17171974,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Explosion|>6|Lv.3\000t\000\0000000000" },
    { .id = 109,
        .effect = 56,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 60,
        .rangeX = 12,
        .rangeY = 12,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 17303560,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 1,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Explosion|>6|Lv.4\000t\000\0000000000" },
    { .id = 110,
        .effect = 57,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 36,
        .rangeX = 15,
        .rangeY = 15,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 16908802,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 2 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Thunderburst|>6|Lv.1\0000000000" },
    { .id = 111,
        .effect = 58,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 44,
        .rangeX = 14,
        .rangeY = 14,
        .rangeZ = 14,
        .shape = 1,
        .angle = 0,
        .aoe = 17040388,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 2 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Thunderburst|>6|Lv.2\0000000000" },
    { .id = 112,
        .effect = 59,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 52,
        .rangeX = 13,
        .rangeY = 13,
        .rangeZ = 13,
        .shape = 1,
        .angle = 0,
        .aoe = 17171974,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 2 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Thunderburst|>6|Lv.3\0000000000" },
    { .id = 113,
        .effect = 60,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 60,
        .rangeX = 12,
        .rangeY = 12,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 17303560,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 1,
                           .type = 0,
                           .affinity = 2 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Thunderburst|>6|Lv.4\0000000000" },
    { .id = 114,
        .effect = 61,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 36,
        .rangeX = 15,
        .rangeY = 15,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 16908802,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 3 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Flame|>6|Sphere|>6|Lv.1\000000000" },
    { .id = 115,
        .effect = 62,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 44,
        .rangeX = 14,
        .rangeY = 14,
        .rangeZ = 14,
        .shape = 1,
        .angle = 0,
        .aoe = 17040388,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 3 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Flame|>6|Sphere|>6|Lv.2\000000000" },
    { .id = 116,
        .effect = 63,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 52,
        .rangeX = 13,
        .rangeY = 13,
        .rangeZ = 13,
        .shape = 1,
        .angle = 0,
        .aoe = 17171974,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 3 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Flame|>6|Sphere|>6|Lv.3\000000000" },
    { .id = 117,
        .effect = 64,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 60,
        .rangeX = 12,
        .rangeY = 12,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 17303560,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 1,
                           .type = 0,
                           .affinity = 3 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Flame|>6|Sphere|>6|Lv.4\000000000" },
    { .id = 118,
        .effect = 65,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 36,
        .rangeX = 14,
        .rangeY = 8,
        .rangeZ = 14,
        .shape = 2,
        .angle = 0,
        .aoe = 33686274,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 4 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Gaea|>6|Strike|>6|Lv.1\000\000000000" },
    { .id = 119,
        .effect = 66,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 44,
        .rangeX = 13,
        .rangeY = 7,
        .rangeZ = 13,
        .shape = 2,
        .angle = 0,
        .aoe = 33817604,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 4 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Gaea|>6|Strike|>6|Lv.2\000\000000000" },
    { .id = 120,
        .effect = 67,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 52,
        .rangeX = 12,
        .rangeY = 6,
        .rangeZ = 12,
        .shape = 2,
        .angle = 0,
        .aoe = 33948934,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 4 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Gaea|>6|Strike|>6|Lv.3\000\000000000" },
    { .id = 121,
        .effect = 68,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 60,
        .rangeX = 11,
        .rangeY = 5,
        .rangeZ = 11,
        .shape = 2,
        .angle = 0,
        .aoe = 34080264,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 1,
                           .type = 0,
                           .affinity = 4 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Gaea|>6|Strike|>6|Lv.4\000\000000000" },
    { .id = 122,
        .effect = 69,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 36,
        .rangeX = 15,
        .rangeY = 15,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 16908802,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 5 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Avalanche|>6|Lv.1\000Lv.4\000\000000000" },
    { .id = 123,
        .effect = 70,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 44,
        .rangeX = 14,
        .rangeY = 14,
        .rangeZ = 14,
        .shape = 1,
        .angle = 0,
        .aoe = 17040388,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 5 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Avalanche|>6|Lv.2\000Lv.4\000\000000000" },
    { .id = 124,
        .effect = 71,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 52,
        .rangeX = 13,
        .rangeY = 13,
        .rangeZ = 13,
        .shape = 1,
        .angle = 0,
        .aoe = 17171974,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 5 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Avalanche|>6|Lv.3\000Lv.4\000\000000000" },
    { .id = 125,
        .effect = 72,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 60,
        .rangeX = 12,
        .rangeY = 12,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 17303560,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 1,
                           .type = 0,
                           .affinity = 5 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Avalanche|>6|Lv.4\000Lv.4\000\000000000" },
    { .id = 126,
        .effect = 73,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 38,
        .rangeX = 15,
        .rangeY = 15,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 16908802,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Radial|>6|Surge|>6|Lv.1\000000000" },
    { .id = 127,
        .effect = 74,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 46,
        .rangeX = 14,
        .rangeY = 14,
        .rangeZ = 14,
        .shape = 1,
        .angle = 0,
        .aoe = 17040388,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Radial|>6|Surge|>6|Lv.2\000000000" },
    { .id = 128,
        .effect = 75,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 54,
        .rangeX = 13,
        .rangeY = 13,
        .rangeZ = 13,
        .shape = 1,
        .angle = 0,
        .aoe = 17171974,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Radial|>6|Surge|>6|Lv.3\000000000" },
    { .id = 129,
        .effect = 76,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 62,
        .rangeX = 12,
        .rangeY = 12,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 17303560,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 1,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Radial|>6|Surge|>6|Lv.4\000000000" },
    { .id = 130,
        .effect = 77,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 38,
        .rangeX = 15,
        .rangeY = 15,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 16908802,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Meteor|>6|Lv.1\000ge|>6|Lv.4\000000000" },
    { .id = 131,
        .effect = 78,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 46,
        .rangeX = 14,
        .rangeY = 14,
        .rangeZ = 14,
        .shape = 1,
        .angle = 0,
        .aoe = 17040388,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Meteor|>6|Lv.2\000ge|>6|Lv.4\000000000" },
    { .id = 132,
        .effect = 79,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 54,
        .rangeX = 13,
        .rangeY = 13,
        .rangeZ = 13,
        .shape = 1,
        .angle = 0,
        .aoe = 17171974,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Meteor|>6|Lv.3\000ge|>6|Lv.4\000000000" },
    { .id = 133,
        .effect = 80,
        .unk2_0 = 1,
        .type = 1,
        .target = 6,
        .cost = 62,
        .rangeX = 12,
        .rangeY = 12,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 17303560,
        .flags = 2424307712u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 1,
                           .type = 0,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Meteor|>6|Lv.4\000ge|>6|Lv.4\000000000" },
    { .id = 134,
        .effect = 81,
        .unk2_0 = 1,
        .type = 1,
        .target = 12,
        .cost = 35,
        .rangeX = 1,
        .rangeY = 24,
        .rangeZ = 1,
        .shape = 3,
        .angle = 0,
        .aoe = 0,
        .flags = 2415960066u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Tornado\000Lv.4\000ge|>6|Lv.4\000000000" },
    { .id = 135,
        .effect = 82,
        .unk2_0 = 1,
        .type = 1,
        .target = 12,
        .cost = 35,
        .rangeX = 1,
        .rangeY = 24,
        .rangeZ = 1,
        .shape = 3,
        .angle = 0,
        .aoe = 0,
        .flags = 2415960066u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 2 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Thunderbolt\000e|>6|Lv.4\000000000" },
    { .id = 136,
        .effect = 83,
        .unk2_0 = 1,
        .type = 1,
        .target = 12,
        .cost = 35,
        .rangeX = 1,
        .rangeY = 24,
        .rangeZ = 1,
        .shape = 3,
        .angle = 0,
        .aoe = 0,
        .flags = 2415960066u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 3 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Fire|>6|Storm\000e|>6|Lv.4\000000000" },
    { .id = 137,
        .effect = 84,
        .unk2_0 = 1,
        .type = 1,
        .target = 12,
        .cost = 35,
        .rangeX = 1,
        .rangeY = 24,
        .rangeZ = 1,
        .shape = 3,
        .angle = 0,
        .aoe = 0,
        .flags = 2415960066u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 4 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Gravity\000orm\000e|>6|Lv.4\000000000" },
    { .id = 138,
        .effect = 85,
        .unk2_0 = 1,
        .type = 1,
        .target = 12,
        .cost = 35,
        .rangeX = 1,
        .rangeY = 24,
        .rangeZ = 1,
        .shape = 3,
        .angle = 0,
        .aoe = 0,
        .flags = 2415960066u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 5 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Acid|>6|Flow\000\000e|>6|Lv.4\000000000" },
    { .id = 139,
        .effect = 86,
        .unk2_0 = 1,
        .type = 1,
        .target = 12,
        .cost = 65,
        .rangeX = 1,
        .rangeY = 26,
        .rangeZ = 1,
        .shape = 3,
        .angle = 0,
        .aoe = 3072,
        .flags = 2952830978u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 2,
                           .type = 0,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Judgment\000w\000\000e|>6|Lv.4\000000000" },
    { .id = 140,
        .effect = 87,
        .unk2_0 = 1,
        .type = 1,
        .target = 12,
        .cost = 65,
        .rangeX = 1,
        .rangeY = 34,
        .rangeZ = 1,
        .shape = 3,
        .angle = 0,
        .aoe = 6400,
        .flags = 2952830978u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 5,
                           .hitFunction = 5,
                           .statCalculator = 3,
                           .statFactor = 2,
                           .type = 0,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Apocalypse\000\000e|>6|Lv.4\000000000" },
    { .id = 141,
        .effect = 88,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 2,
        .rangeX = 12,
        .rangeY = 12,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2421194753u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 3,
                           .affinity = 7 },
            { .effect = 15,
                .prerequisiteFunction = 15,
                .hitFunction = 3,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Stun|>6|Blast\000e|>6|Lv.4\000000000" },
    { .id = 142,
        .effect = 89,
        .unk2_0 = 1,
        .type = 0,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 269484032,
        .unk10 = 0,
        .hitParams = { { .effect = 0,
                           .prerequisiteFunction = 0,
                           .hitFunction = 0,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "untitled\000st\000e|>6|Lv.4\000000000" },
    { .id = 143,
        .effect = 90,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 5,
        .rangeX = 14,
        .rangeY = 14,
        .rangeZ = 14,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2417008641u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 5,
                           .type = 1,
                           .affinity = 5 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Tidal|>6|Rush\000e|>6|Lv.4\000000000" },
    { .id = 144,
        .effect = 91,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 2,
        .rangeX = 14,
        .rangeY = 14,
        .rangeZ = 14,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2417000448u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 2,
                           .type = 3,
                           .affinity = 7 },
            { .effect = 18,
                .prerequisiteFunction = 25,
                .hitFunction = 3,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Blasphemous|>6|Howl\000000000" },
    { .id = 145,
        .effect = 92,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 5,
        .rangeX = 20,
        .rangeY = 18,
        .rangeZ = 20,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2417008640u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 5,
                           .type = 1,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Tail|>6|Attack\000Howl\000000000" },
    { .id = 146,
        .effect = 93,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 5,
        .rangeX = 20,
        .rangeY = 18,
        .rangeZ = 20,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2417008640u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 5,
                           .type = 1,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Tail|>6|Attack\000Howl\000000000" },
    { .id = 147,
        .effect = 94,
        .unk2_0 = 1,
        .type = 2,
        .target = 12,
        .cost = 3,
        .rangeX = 1,
        .rangeY = 14,
        .rangeZ = 1,
        .shape = 3,
        .angle = 0,
        .aoe = 1536,
        .flags = 2417000450u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 1,
                           .affinity = 3 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Fire|>6|Breath\000Howl\000000000" },
    { .id = 148,
        .effect = 95,
        .unk2_0 = 1,
        .type = 2,
        .target = 12,
        .cost = 3,
        .rangeX = 4,
        .rangeY = 28,
        .rangeZ = 4,
        .shape = 3,
        .angle = 0,
        .aoe = 3584,
        .flags = 2953871361u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 1,
                           .affinity = 3 },
            { .effect = 35,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Fire|>6|Breath\000Howl\000000000" },
    { .id = 149,
        .effect = 96,
        .unk2_0 = 1,
        .type = 2,
        .target = 12,
        .cost = 3,
        .rangeX = 9,
        .rangeY = 36,
        .rangeZ = 9,
        .shape = 3,
        .angle = 0,
        .aoe = 4608,
        .flags = 2953879553u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 1,
                           .affinity = 4 },
            { .effect = 35,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Acid|>6|Breath\000Howl\000000000" },
    { .id = 150,
        .effect = 97,
        .unk2_0 = 1,
        .type = 5,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 269484032,
        .unk10 = 0,
        .hitParams = { { .effect = 0,
                           .prerequisiteFunction = 0,
                           .hitFunction = 0,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "untitled\000ath\000Howl\000000000" },
    { .id = 151,
        .effect = 98,
        .unk2_0 = 1,
        .type = 2,
        .target = 12,
        .cost = 2,
        .rangeX = 1,
        .rangeY = 10,
        .rangeZ = 1,
        .shape = 3,
        .angle = 0,
        .aoe = 1536,
        .flags = 2953871362u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 1,
                           .type = 1,
                           .affinity = 4 },
            { .effect = 35,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Acid|>6|Breath\000Howl\000000000" },
    { .id = 152,
        .effect = 99,
        .unk2_0 = 1,
        .type = 2,
        .target = 12,
        .cost = 3,
        .rangeX = 9,
        .rangeY = 36,
        .rangeZ = 9,
        .shape = 3,
        .angle = 0,
        .aoe = 4608,
        .flags = 2953879553u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 1,
                           .affinity = 7 },
            { .effect = 35,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Rot|>6|Breath\000\000Howl\000000000" },
    { .id = 153,
        .effect = 100,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 1,
        .rangeX = 13,
        .rangeY = 13,
        .rangeZ = 13,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2152775680u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 3,
                           .type = 1,
                           .affinity = 2 },
            { .effect = 15,
                .prerequisiteFunction = 22,
                .hitFunction = 3,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Caeser's|>6|Thrust\000\000000000" },
    { .id = 154,
        .effect = 101,
        .unk2_0 = 1,
        .type = 2,
        .target = 12,
        .cost = 3,
        .rangeX = 9,
        .rangeY = 36,
        .rangeZ = 9,
        .shape = 3,
        .angle = 0,
        .aoe = 4608,
        .flags = 2953879553u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 1,
                           .affinity = 3 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Thermal|>6|Breath\000\000\000000000" },
    { .id = 155,
        .effect = 102,
        .unk2_0 = 1,
        .type = 2,
        .target = 12,
        .cost = 3,
        .rangeX = 9,
        .rangeY = 36,
        .rangeZ = 9,
        .shape = 3,
        .angle = 0,
        .aoe = 4608,
        .flags = 2953879553u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 1,
                           .affinity = 2 },
            { .effect = 35,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Thunder|>6|Breath\000\000\000000000" },
    { .id = 156,
        .effect = 103,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 1,
        .rangeX = 13,
        .rangeY = 13,
        .rangeZ = 13,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2152775680u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 3,
                           .type = 2,
                           .affinity = 3 },
            { .effect = 59,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 3,
                .statFactor = 5,
                .type = 0,
                .affinity = 0 } },
        .name = "Heaven's|>6|Tear\000\000\000\000000000" },
    { .id = 157,
        .effect = 104,
        .unk2_0 = 1,
        .type = 2,
        .target = 12,
        .cost = 3,
        .rangeX = 9,
        .rangeY = 36,
        .rangeZ = 9,
        .shape = 3,
        .angle = 0,
        .aoe = 4608,
        .flags = 2953879553u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 1,
                           .affinity = 3 },
            { .effect = 35,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Searing|>6|Breath\000\000\000000000" },
    { .id = 158,
        .effect = 105,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 1,
        .rangeX = 13,
        .rangeY = 13,
        .rangeZ = 13,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2152775680u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 3,
                           .type = 1,
                           .affinity = 4 },
            { .effect = 17,
                .prerequisiteFunction = 24,
                .hitFunction = 3,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Tyrant's|>6|Mace\000\000\000\000000000" },
    { .id = 159,
        .effect = 106,
        .unk2_0 = 1,
        .type = 2,
        .target = 12,
        .cost = 3,
        .rangeX = 9,
        .rangeY = 36,
        .rangeZ = 9,
        .shape = 3,
        .angle = 0,
        .aoe = 4608,
        .flags = 2953879553u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 1,
                           .affinity = 5 },
            { .effect = 35,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Frost|>6|Breath\000\000\000\000\000000000" },
    { .id = 160,
        .effect = 107,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 1,
        .rangeX = 13,
        .rangeY = 13,
        .rangeZ = 13,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2152775680u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 3,
                           .type = 3,
                           .affinity = 5 },
            { .effect = 16,
                .prerequisiteFunction = 23,
                .hitFunction = 3,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Raven|>6|Eye\000th\000\000\000\000\000000000" },
    { .id = 161,
        .effect = 108,
        .unk2_0 = 1,
        .type = 2,
        .target = 12,
        .cost = 3,
        .rangeX = 9,
        .rangeY = 36,
        .rangeZ = 9,
        .shape = 3,
        .angle = 0,
        .aoe = 4608,
        .flags = 2953879553u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 1,
                           .affinity = 6 },
            { .effect = 59,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 3,
                .statFactor = 5,
                .type = 0,
                .affinity = 0 } },
        .name = "Divine|>6|Breath\000\000\000\000000000" },
    { .id = 162,
        .effect = 109,
        .unk2_0 = 1,
        .type = 2,
        .target = 12,
        .cost = 3,
        .rangeX = 9,
        .rangeY = 36,
        .rangeZ = 9,
        .shape = 3,
        .angle = 0,
        .aoe = 4608,
        .flags = 2953879553u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 1,
                           .affinity = 7 },
            { .effect = 16,
                .prerequisiteFunction = 23,
                .hitFunction = 3,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Poison|>6|Breath\000\000\000\000000000" },
    { .id = 163,
        .effect = 110,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 2,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 3,
        .angle = 0,
        .aoe = 0,
        .flags = 2421194753u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 3,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Mind|>6|Blast\000th\000\000\000\000000000" },
    { .id = 164,
        .effect = 111,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 2,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 3,
        .angle = 0,
        .aoe = 0,
        .flags = 2421194753u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 3,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Mind|>6|Blast\000th\000\000\000\000000000" },
    { .id = 165,
        .effect = 112,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 4,
        .rangeX = 9,
        .rangeY = 9,
        .rangeZ = 9,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2148581377u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 2,
                           .type = 3,
                           .affinity = 1 },
            { .effect = 17,
                .prerequisiteFunction = 24,
                .hitFunction = 3,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Numbing|>6|Hook\000\000\000\000\000000000" },
    { .id = 166,
        .effect = 113,
        .unk2_0 = 1,
        .type = 5,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 269484032,
        .unk10 = 0,
        .hitParams = { { .effect = 0,
                           .prerequisiteFunction = 0,
                           .hitFunction = 0,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "untitled\000Hook\000\000\000\000\000000000" },
    { .id = 167,
        .effect = 114,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 4,
        .rangeX = 9,
        .rangeY = 9,
        .rangeZ = 9,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2148581376u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 2,
                           .type = 2,
                           .affinity = 1 },
            { .effect = 17,
                .prerequisiteFunction = 24,
                .hitFunction = 3,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Numbing|>6|Needle\000\000\000000000" },
    { .id = 168,
        .effect = 115,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 4,
        .rangeX = 9,
        .rangeY = 9,
        .rangeZ = 9,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2148581377u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 2,
                           .affinity = 1 },
            { .effect = 62,
                .prerequisiteFunction = 3,
                .hitFunction = 1,
                .statCalculator = 1,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Bloodsuck\000eedle\000\000\000000000" },
    { .id = 169,
        .effect = 116,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 2,
        .rangeX = 8,
        .rangeY = 8,
        .rangeZ = 8,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2152775681u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 5,
                           .type = 1,
                           .affinity = 7 },
            { .effect = 35,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Acid|>6|Sneeze\000le\000\000\000000000" },
    { .id = 170,
        .effect = 117,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 2,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2148581377u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 3,
                           .type = 3,
                           .affinity = 5 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Spiral|>6|Shell\000e\000\000\000000000" },
    { .id = 171,
        .effect = 118,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 5,
        .rangeX = 24,
        .rangeY = 10,
        .rangeZ = 24,
        .shape = 2,
        .angle = 0,
        .aoe = 3584,
        .flags = 2685444097u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 3,
                           .type = 1,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Granite|>6|Punch\000\000\000\000000000" },
    { .id = 172,
        .effect = 119,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 2,
        .rangeX = 14,
        .rangeY = 14,
        .rangeZ = 14,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2148581376u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 2,
                           .type = 3,
                           .affinity = 1 },
            { .effect = 62,
                .prerequisiteFunction = 3,
                .hitFunction = 1,
                .statCalculator = 1,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Devitalize\000nch\000\000\000\000000000" },
    { .id = 173,
        .effect = 120,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 3,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2417000449u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 2,
                           .type = 1,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Poltergeist\000ch\000\000\000\000000000" },
    { .id = 174,
        .effect = 121,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 3,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2417000449u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Reaper's|>6|Scythe\000\000000000" },
    { .id = 175,
        .effect = 122,
        .unk2_0 = 1,
        .type = 5,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 269484032,
        .unk10 = 0,
        .hitParams = { { .effect = 0,
                           .prerequisiteFunction = 0,
                           .hitFunction = 0,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "untitled\0006Scythe\000\000000000" },
    { .id = 176,
        .effect = 123,
        .unk2_0 = 1,
        .type = 5,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 269484032,
        .unk10 = 0,
        .hitParams = { { .effect = 0,
                           .prerequisiteFunction = 0,
                           .hitFunction = 0,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "untitled\0006Scythe\000\000000000" },
    { .id = 177,
        .effect = 124,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 5,
        .rangeX = 10,
        .rangeY = 15,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2148581378u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 1,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Giga|>6|Rush\000cythe\000\000000000" },
    { .id = 178,
        .effect = 125,
        .unk2_0 = 1,
        .type = 2,
        .target = 12,
        .cost = 3,
        .rangeX = 8,
        .rangeY = 28,
        .rangeZ = 16,
        .shape = 3,
        .angle = 0,
        .aoe = 4096,
        .flags = 2685444097u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 1,
                           .affinity = 5 },
            { .effect = 35,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Aqua|>6|Bubble\000the\000\000000000" },
    { .id = 179,
        .effect = 126,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 2,
        .rangeX = 9,
        .rangeY = 10,
        .rangeZ = 9,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2152775681u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 1,
                           .type = 1,
                           .affinity = 4 },
            { .effect = 16,
                .prerequisiteFunction = 23,
                .hitFunction = 3,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Poison|>6|Sneeze\000e\000\000000000" },
    { .id = 180,
        .effect = 127,
        .unk2_0 = 1,
        .type = 2,
        .target = 7,
        .cost = 2,
        .rangeX = 9,
        .rangeY = 10,
        .rangeZ = 9,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2152775681u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 1,
                           .type = 1,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Acrid|>6|Ooze\000ze\000e\000\000000000" },
    { .id = 181,
        .effect = 128,
        .unk2_0 = 1,
        .type = 2,
        .target = 8,
        .cost = 15,
        .rangeX = 16,
        .rangeY = 16,
        .rangeZ = 16,
        .shape = 1,
        .angle = 0,
        .aoe = 17171974,
        .flags = 1594916865u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 1,
                           .type = 1,
                           .affinity = 7 },
            { .effect = 58,
                .prerequisiteFunction = 2,
                .hitFunction = 3,
                .statCalculator = 2,
                .statFactor = 0,
                .type = 3,
                .affinity = 6 } },
        .name = "Bloody|>6|Sin\000ze\000e\000\000000000" },
    { .id = 182,
        .effect = 129,
        .unk2_0 = 1,
        .type = 2,
        .target = 12,
        .cost = 5,
        .rangeX = 1,
        .rangeY = 24,
        .rangeZ = 1,
        .shape = 3,
        .angle = 0,
        .aoe = 0,
        .flags = 2417000449u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 2,
                           .statFactor = 0,
                           .type = 1,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Last|>6|Ascension\000\000\000000000" },
    { .id = 183,
        .effect = 130,
        .unk2_0 = 1,
        .type = 5,
        .target = 0,
        .cost = 0,
        .rangeX = 0,
        .rangeY = 0,
        .rangeZ = 0,
        .shape = 0,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 0,
                           .prerequisiteFunction = 0,
                           .hitFunction = 0,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "untitled\000ension\000\000\000000000" },
    { .id = 184,
        .effect = 131,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 25,
        .rangeX = 20,
        .rangeY = 19,
        .rangeZ = 20,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 1,
                           .type = 1,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Whistle|>6|Sting\000\000\000\000000000" },
    { .id = 185,
        .effect = 132,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 40,
        .rangeX = 17,
        .rangeY = 16,
        .rangeZ = 17,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 1,
                           .affinity = 7 },
            { .effect = 15,
                .prerequisiteFunction = 22,
                .hitFunction = 3,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Shadoweave\000ing\000\000\000\000000000" },
    { .id = 186,
        .effect = 133,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 55,
        .rangeX = 14,
        .rangeY = 13,
        .rangeZ = 14,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 3,
                           .affinity = 0 },
            { .effect = 58,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 25,
                .statFactor = 0,
                .type = 3,
                .affinity = 0 } },
        .name = "Double|>6|Fang\000g\000\000\000\000000000" },
    { .id = 187,
        .effect = 134,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 75,
        .rangeX = 11,
        .rangeY = 10,
        .rangeZ = 11,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415927296u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 3,
                           .type = 3,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Wyrm|>6|Scorn\000\000g\000\000\000\000000000" },
    { .id = 188,
        .effect = 135,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 25,
        .rangeX = 19,
        .rangeY = 18,
        .rangeZ = 19,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 1,
                           .type = 3,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Rending|>6|Gale\000\000\000\000\000000000" },
    { .id = 189,
        .effect = 136,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 40,
        .rangeX = 16,
        .rangeY = 15,
        .rangeZ = 16,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 2,
                           .affinity = 0 },
            { .effect = 16,
                .prerequisiteFunction = 23,
                .hitFunction = 3,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Vile|>6|Scar\000le\000\000\000\000\000000000" },
    { .id = 190,
        .effect = 137,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 55,
        .rangeX = 13,
        .rangeY = 12,
        .rangeZ = 13,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 2,
                           .affinity = 5 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Cherry|>6|Ronde\000\000\000\000\000000000" },
    { .id = 191,
        .effect = 138,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 75,
        .rangeX = 10,
        .rangeY = 9,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415927296u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 3,
                           .type = 2,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Papillon|>6|Reel\000\000\000\000000000" },
    { .id = 192,
        .effect = 139,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 25,
        .rangeX = 18,
        .rangeY = 17,
        .rangeZ = 18,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 1,
                           .type = 3,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Sunder\000n|>6|Reel\000\000\000\000000000" },
    { .id = 193,
        .effect = 140,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 40,
        .rangeX = 15,
        .rangeY = 14,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 2,
                           .affinity = 2 },
            { .effect = 15,
                .prerequisiteFunction = 22,
                .hitFunction = 3,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Thunderwave\000el\000\000\000\000000000" },
    { .id = 194,
        .effect = 141,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 55,
        .rangeX = 12,
        .rangeY = 11,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 2,
                           .affinity = 0 },
            { .effect = 58,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 25,
                .statFactor = 0,
                .type = 2,
                .affinity = 0 } },
        .name = "Swallow|>6|Slash\000\000\000\000000000" },
    { .id = 195,
        .effect = 142,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 75,
        .rangeX = 9,
        .rangeY = 8,
        .rangeZ = 9,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415927296u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 3,
                           .type = 2,
                           .affinity = 6 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Advent|>6|Sign\000h\000\000\000\000000000" },
    { .id = 196,
        .effect = 143,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 25,
        .rangeX = 19,
        .rangeY = 18,
        .rangeZ = 19,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 1,
                           .type = 1,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Mistral|>6|Edge\000\000\000\000\000000000" },
    { .id = 197,
        .effect = 144,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 40,
        .rangeX = 16,
        .rangeY = 15,
        .rangeZ = 16,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 1,
                           .affinity = 2 },
            { .effect = 17,
                .prerequisiteFunction = 24,
                .hitFunction = 3,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Glacial|>6|Gale\000\000\000\000\000000000" },
    { .id = 198,
        .effect = 145,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 55,
        .rangeX = 13,
        .rangeY = 12,
        .rangeZ = 13,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 2,
                           .affinity = 0 },
            { .effect = 59,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 3,
                .statFactor = 5,
                .type = 0,
                .affinity = 0 } },
        .name = "Killer|>6|Mantis\000\000\000\000000000" },
    { .id = 199,
        .effect = 146,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 75,
        .rangeX = 10,
        .rangeY = 9,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415927296u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 3,
                           .type = 1,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Black|>6|Nebula\000\000\000\000\000000000" },
    { .id = 200,
        .effect = 147,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 25,
        .rangeX = 18,
        .rangeY = 17,
        .rangeZ = 18,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 1,
                           .type = 1,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Bear|>6|Claw\000la\000\000\000\000\000000000" },
    { .id = 201,
        .effect = 148,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 40,
        .rangeX = 15,
        .rangeY = 14,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 1,
                           .affinity = 0 },
            { .effect = 18,
                .prerequisiteFunction = 25,
                .hitFunction = 3,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Accursed|>6|Umbra\000\000\000000000" },
    { .id = 202,
        .effect = 149,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 55,
        .rangeX = 12,
        .rangeY = 11,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 1,
                           .affinity = 0 },
            { .effect = 35,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Iron|>6|Ripper\000ra\000\000\000000000" },
    { .id = 203,
        .effect = 150,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 75,
        .rangeX = 9,
        .rangeY = 8,
        .rangeZ = 9,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415927296u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 3,
                           .type = 2,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Emetic|>6|Bomb\000ra\000\000\000000000" },
    { .id = 204,
        .effect = 151,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 25,
        .rangeX = 19,
        .rangeY = 18,
        .rangeZ = 19,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 1,
                           .type = 1,
                           .affinity = 3 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Sirocco\000Bomb\000ra\000\000\000000000" },
    { .id = 205,
        .effect = 152,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 40,
        .rangeX = 16,
        .rangeY = 15,
        .rangeZ = 16,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 3,
                           .affinity = 0 },
            { .effect = 66,
                .prerequisiteFunction = 3,
                .hitFunction = 1,
                .statCalculator = 24,
                .statFactor = 5,
                .type = 0,
                .affinity = 0 } },
        .name = "Riskbreak\000mb\000ra\000\000\000000000" },
    { .id = 206,
        .effect = 153,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 55,
        .rangeX = 13,
        .rangeY = 12,
        .rangeZ = 13,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 1,
                           .affinity = 4 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Gravis|>6|Aether\000\000\000\000000000" },
    { .id = 207,
        .effect = 154,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 75,
        .rangeX = 10,
        .rangeY = 9,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415927296u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 3,
                           .type = 1,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Trinity|>6|Pulse\000\000\000\000000000" },
    { .id = 208,
        .effect = 155,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 25,
        .rangeX = 18,
        .rangeY = 17,
        .rangeZ = 18,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 1,
                           .type = 1,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Bonecrusher\000se\000\000\000\000000000" },
    { .id = 209,
        .effect = 156,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 40,
        .rangeX = 15,
        .rangeY = 14,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 1,
                           .affinity = 2 },
            { .effect = 17,
                .prerequisiteFunction = 24,
                .hitFunction = 3,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Quickshock\000\000se\000\000\000\000000000" },
    { .id = 210,
        .effect = 157,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 55,
        .rangeX = 12,
        .rangeY = 11,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 1,
                           .affinity = 0 },
            { .effect = 58,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 25,
                .statFactor = 0,
                .type = 1,
                .affinity = 3 } },
        .name = "Ignis|>6|Wheel\000e\000\000\000\000000000" },
    { .id = 211,
        .effect = 158,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 75,
        .rangeX = 9,
        .rangeY = 8,
        .rangeZ = 9,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415927296u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 3,
                           .type = 1,
                           .affinity = 6 },
            { .effect = 58,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 25,
                .statFactor = 0,
                .type = 1,
                .affinity = 7 } },
        .name = "Hex|>6|Flux\000el\000e\000\000\000\000000000" },
    { .id = 212,
        .effect = 159,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 25,
        .rangeX = 18,
        .rangeY = 17,
        .rangeZ = 18,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 1,
                           .type = 3,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Ruination\000el\000e\000\000\000\000000000" },
    { .id = 213,
        .effect = 160,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 40,
        .rangeX = 15,
        .rangeY = 14,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 3,
                           .affinity = 2 },
            { .effect = 4,
                .prerequisiteFunction = 12,
                .hitFunction = 3,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Scythe|>6|Wind\000e\000\000\000\000000000" },
    { .id = 214,
        .effect = 161,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 55,
        .rangeX = 12,
        .rangeY = 11,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 3,
                           .affinity = 0 },
            { .effect = 35,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Giga|>6|Tempest\000\000\000\000\000000000" },
    { .id = 215,
        .effect = 162,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 75,
        .rangeX = 9,
        .rangeY = 8,
        .rangeZ = 9,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415927296u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 3,
                           .type = 3,
                           .affinity = 5 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Spiral|>6|Scourge\000\000\000000000" },
    { .id = 216,
        .effect = 163,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 25,
        .rangeX = 17,
        .rangeY = 16,
        .rangeZ = 17,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 1,
                           .type = 3,
                           .affinity = 7 },
            { .effect = 58,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 25,
                .statFactor = 0,
                .type = 3,
                .affinity = 3 } },
        .name = "Brimstone|>6|Hail\000\000\000000000" },
    { .id = 217,
        .effect = 164,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 40,
        .rangeX = 14,
        .rangeY = 13,
        .rangeZ = 14,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 3,
                           .affinity = 6 },
            { .effect = 58,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 25,
                .statFactor = 0,
                .type = 3,
                .affinity = 2 } },
        .name = "Heaven's|>6|Scorn\000\000\000000000" },
    { .id = 218,
        .effect = 165,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 55,
        .rangeX = 11,
        .rangeY = 10,
        .rangeZ = 11,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 3,
                           .affinity = 7 },
            { .effect = 58,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 25,
                .statFactor = 0,
                .type = 3,
                .affinity = 4 } },
        .name = "Death|>6|Wail\000orn\000\000\000000000" },
    { .id = 219,
        .effect = 166,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 75,
        .rangeX = 8,
        .rangeY = 7,
        .rangeZ = 8,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147508224u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 3,
                           .type = 3,
                           .affinity = 6 },
            { .effect = 58,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 25,
                .statFactor = 0,
                .type = 3,
                .affinity = 5 } },
        .name = "Sanctus|>6|Flare\000\000\000\000000000" },
    { .id = 220,
        .effect = 167,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 25,
        .rangeX = 21,
        .rangeY = 20,
        .rangeZ = 21,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 2,
                           .type = 1,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Lotus|>6|Palm\000re\000\000\000\000000000" },
    { .id = 221,
        .effect = 168,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 40,
        .rangeX = 18,
        .rangeY = 17,
        .rangeZ = 18,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2147500032u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 3,
                           .type = 1,
                           .affinity = 1 },
            { .effect = 17,
                .prerequisiteFunction = 24,
                .hitFunction = 3,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Vertigo\000alm\000re\000\000\000\000000000" },
    { .id = 222,
        .effect = 169,
        .unk2_0 = 1,
        .type = 3,
        .target = 7,
        .cost = 55,
        .rangeX = 15,
        .rangeY = 14,
        .rangeZ = 15,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415919104u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 3,
                           .type = 1,
                           .affinity = 6 },
            { .effect = 58,
                .prerequisiteFunction = 1,
                .hitFunction = 1,
                .statCalculator = 25,
                .statFactor = 0,
                .type = 1,
                .affinity = 6 } },
        .name = "Vermillion|>6|Aura\000\000000000" },
    { .id = 223,
        .effect = 170,
        .unk2_0 = 1,
        .type = 3,
        .target = 3,
        .cost = 75,
        .rangeX = 12,
        .rangeY = 11,
        .rangeZ = 12,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415927296u,
        .unk10 = 0,
        .hitParams = { { .effect = 58,
                           .prerequisiteFunction = 2,
                           .hitFunction = 3,
                           .statCalculator = 25,
                           .statFactor = 5,
                           .type = 1,
                           .affinity = 7 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Retribution\000Aura\000\000000000" },
    { .id = 224,
        .effect = 171,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1476431872u,
        .unk10 = 0,
        .hitParams = { { .effect = 62,
                           .prerequisiteFunction = 5,
                           .hitFunction = 2,
                           .statCalculator = 15,
                           .statFactor = 10,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Recover|>6|50|>6|HP\000\000\000000000" },
    { .id = 225,
        .effect = 172,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1476431872u,
        .unk10 = 0,
        .hitParams = { { .effect = 62,
                           .prerequisiteFunction = 5,
                           .hitFunction = 2,
                           .statCalculator = 15,
                           .statFactor = 20,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Recover|>6|100|>6|HP\000\000000000" },
    { .id = 226,
        .effect = 173,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1476431872u,
        .unk10 = 0,
        .hitParams = { { .effect = 62,
                           .prerequisiteFunction = 5,
                           .hitFunction = 2,
                           .statCalculator = 15,
                           .statFactor = 30,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Recover|>6|150|>6|HP\000\000000000" },
    { .id = 227,
        .effect = 174,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1476431872u,
        .unk10 = 0,
        .hitParams = { { .effect = 62,
                           .prerequisiteFunction = 5,
                           .hitFunction = 2,
                           .statCalculator = 16,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "HP|>6|Full\000150|>6|HP\000\000000000" },
    { .id = 228,
        .effect = 175,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1409323008u,
        .unk10 = 0,
        .hitParams = { { .effect = 63,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 15,
                           .statFactor = 5,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Recharge|>6|25|>6|MP\000\000000000" },
    { .id = 229,
        .effect = 176,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1409323008u,
        .unk10 = 0,
        .hitParams = { { .effect = 63,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 15,
                           .statFactor = 10,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Recharge|>6|50|>6|MP\000\000000000" },
    { .id = 230,
        .effect = 177,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1409323008u,
        .unk10 = 0,
        .hitParams = { { .effect = 63,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 15,
                           .statFactor = 20,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Recharge|>6|100|>6|MP\000000000" },
    { .id = 231,
        .effect = 178,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1409323008u,
        .unk10 = 0,
        .hitParams = { { .effect = 63,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 17,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "MP|>6|Full\0006100|>6|MP\000000000" },
    { .id = 232,
        .effect = 179,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1543540736u,
        .unk10 = 0,
        .hitParams = { { .effect = 62,
                           .prerequisiteFunction = 5,
                           .hitFunction = 2,
                           .statCalculator = 15,
                           .statFactor = 20,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 63,
                .prerequisiteFunction = 2,
                .hitFunction = 2,
                .statCalculator = 15,
                .statFactor = 20,
                .type = 0,
                .affinity = 6 } },
        .name = "HP|>6|&|>6|MP|>6|Recover|>6|100\000" },
    { .id = 233,
        .effect = 180,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1543540736u,
        .unk10 = 0,
        .hitParams = { { .effect = 62,
                           .prerequisiteFunction = 5,
                           .hitFunction = 2,
                           .statCalculator = 16,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 63,
                .prerequisiteFunction = 2,
                .hitFunction = 2,
                .statCalculator = 17,
                .statFactor = 0,
                .type = 0,
                .affinity = 6 } },
        .name = "HP|>6|&|>6|MP|>6|Full\000er|>6|100\000" },
    { .id = 234,
        .effect = 181,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1493209088u,
        .unk10 = 0,
        .hitParams = { { .effect = 62,
                           .prerequisiteFunction = 5,
                           .hitFunction = 2,
                           .statCalculator = 15,
                           .statFactor = 5,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 66,
                .prerequisiteFunction = 2,
                .hitFunction = 2,
                .statCalculator = 15,
                .statFactor = 5,
                .type = 0,
                .affinity = 0 } },
        .name = "HP|>6|&|>6|RISK|>6|25\000er|>6|100\000" },
    { .id = 235,
        .effect = 182,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1493209088u,
        .unk10 = 0,
        .hitParams = { { .effect = 62,
                           .prerequisiteFunction = 5,
                           .hitFunction = 2,
                           .statCalculator = 15,
                           .statFactor = 10,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 66,
                .prerequisiteFunction = 2,
                .hitFunction = 2,
                .statCalculator = 15,
                .statFactor = 10,
                .type = 0,
                .affinity = 0 } },
        .name = "HP|>6|&|>6|RISK|>6|50\000er|>6|100\000" },
    { .id = 236,
        .effect = 183,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1375768576u,
        .unk10 = 0,
        .hitParams = { { .effect = 27,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Cure|>6|Paralysis\000er|>6|100\000" },
    { .id = 237,
        .effect = 184,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1375768576u,
        .unk10 = 0,
        .hitParams = { { .effect = 28,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Cure|>6|Poison\000is\000er|>6|100\000" },
    { .id = 238,
        .effect = 185,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1375768576u,
        .unk10 = 0,
        .hitParams = { { .effect = 29,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Cure|>6|Curse\000\000is\000er|>6|100\000" },
    { .id = 239,
        .effect = 186,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1375768576u,
        .unk10 = 0,
        .hitParams = { { .effect = 30,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Cure|>6|Numbness\000\000er|>6|100\000" },
    { .id = 240,
        .effect = 187,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1375768576u,
        .unk10 = 0,
        .hitParams = { { .effect = 32,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Cureall\000mbness\000\000er|>6|100\000" },
    { .id = 241,
        .effect = 188,
        .unk2_0 = 1,
        .type = 5,
        .target = 13,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 268480512,
        .unk10 = 0,
        .hitParams = { { .effect = 33,
                           .prerequisiteFunction = 6,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Mark|>6|Trap\000ess\000\000er|>6|100\000" },
    { .id = 242,
        .effect = 189,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1361088512u,
        .unk10 = 0,
        .hitParams = { { .effect = 31,
                           .prerequisiteFunction = 2,
                           .hitFunction = 5,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 0 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Magic|>6|Cancel\000\000\000er|>6|100\000" },
    { .id = 243,
        .effect = 190,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1361088512u,
        .unk10 = 0,
        .hitParams = { { .effect = 66,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 15,
                           .statFactor = 5,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "RISK|>6|-25\000cel\000\000\000er|>6|100\000" },
    { .id = 244,
        .effect = 191,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1361088512u,
        .unk10 = 0,
        .hitParams = { { .effect = 66,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 15,
                           .statFactor = 10,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "RISK|>6|-50\000cel\000\000\000er|>6|100\000" },
    { .id = 245,
        .effect = 192,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1361088512u,
        .unk10 = 0,
        .hitParams = { { .effect = 66,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 15,
                           .statFactor = 15,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "RISK|>6|-75\000cel\000\000\000er|>6|100\000" },
    { .id = 246,
        .effect = 193,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1361088512u,
        .unk10 = 0,
        .hitParams = { { .effect = 66,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 26,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "No|>6|RISK\000\000cel\000\000\000er|>6|100\000" },
    { .id = 247,
        .effect = 194,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1358991360u,
        .unk10 = 0,
        .hitParams = { { .effect = 10,
                           .prerequisiteFunction = 18,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "Quicken\000\000\000cel\000\000\000er|>6|100\000" },
    { .id = 248,
        .effect = 195,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1358991360u,
        .unk10 = 0,
        .hitParams = { { .effect = 50,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "STR-up\000\000\000\000cel\000\000\000er|>6|100\000" },
    { .id = 249,
        .effect = 196,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1358991360u,
        .unk10 = 0,
        .hitParams = { { .effect = 51,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "INT-up\000\000\000\000cel\000\000\000er|>6|100\000" },
    { .id = 250,
        .effect = 197,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1358991360u,
        .unk10 = 0,
        .hitParams = { { .effect = 52,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "AGL-up\000\000\000\000cel\000\000\000er|>6|100\000" },
    { .id = 251,
        .effect = 198,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1358991360u,
        .unk10 = 0,
        .hitParams = { { .effect = 53,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "HP-up\000\000\000\000\000cel\000\000\000er|>6|100\000" },
    { .id = 252,
        .effect = 199,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 1358991360u,
        .unk10 = 0,
        .hitParams = { { .effect = 54,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "MP-up\000\000\000\000\000cel\000\000\000er|>6|100\000" },
    { .id = 253,
        .effect = 200,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2432733184u,
        .unk10 = 0,
        .hitParams = { { .effect = 55,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "STR-down\000\000cel\000\000\000er|>6|100\000" },
    { .id = 254,
        .effect = 201,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415955968u,
        .unk10 = 0,
        .hitParams = { { .effect = 56,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "INT-down\000\000cel\000\000\000er|>6|100\000" },
    { .id = 255,
        .effect = 202,
        .unk2_0 = 1,
        .type = 5,
        .target = 1,
        .cost = 0,
        .rangeX = 10,
        .rangeY = 10,
        .rangeZ = 10,
        .shape = 1,
        .angle = 0,
        .aoe = 0,
        .flags = 2415955968u,
        .unk10 = 0,
        .hitParams = { { .effect = 57,
                           .prerequisiteFunction = 2,
                           .hitFunction = 2,
                           .statCalculator = 0,
                           .statFactor = 0,
                           .type = 0,
                           .affinity = 1 },
            { .effect = 0,
                .prerequisiteFunction = 0,
                .hitFunction = 0,
                .statCalculator = 0,
                .statFactor = 0,
                .type = 0,
                .affinity = 0 } },
        .name = "AGL-down\000\000cel\000\000\000er|>6|100\000" } };
#pragma vsstring(end)

int D_8004EF1C = 32;
*/

extern int randArr[97];
/* Each large motor's cursor and ticks occupy the next slot's two leading words. */
padAct_t _padAct[3];
#ifdef ROOD_PC
void* pc_snapshot_vibration_pattern(unsigned slot)
{
    return &_padAct[slot].pattern;
}
#endif
/* The heap's two list heads: native, the header holds real pointers. */
vs_main_HeapHeader heapA;
/* The heap's capacity: the original's, until a request does not fit (_growHeap). */
u_int vs_main_heapCapacity = ROOD_HEAP_ORIGINAL;
soundData_t vs_main_soundData; /* defined here: it mixes words with pointers (LP64) */
vs_main_HeapHeader heapB;
extern int randIndex;
/* Native: a slot holds a real pointer. */
vs_main_CdQueueSlot _cdQueue[32];

extern u_short _sfxData[];
extern int _resetEnabled;
extern u_int _buttonHeldFrameCount[];
vs_main_disk_t vs_main_disk;
extern _clutState_t _clutState;
#ifdef ROOD_PC
/* Field menus mark the interaction paused until their restore starts.
 * Target selection freezes platforms too, including behind a CAUTION box. */
extern int vs_field_isInteractionPaused;
static unsigned roomRestoreSlots __attribute__((section(".data.rood_host")));
/* Room slots (bits 0..2) the command-menu dim (mode 13: the palette at three quarters, less a little) holds now, and how far the
 * Option pages' preview has faded it out (option_peek.h): the commit shows the base palette that far. */
static unsigned roomDimSlots __attribute__((section(".data.rood_host")));
static float peekRoomLevel __attribute__((section(".data.rood_host")));
static u_short peekRoomClut[14][256] __attribute__((section(".data.rood_host")));
extern float pc_option_peek_level(void) __attribute__((weak));
#endif
extern int vs_main_saveGameClearData;
extern int _inGame;
extern u_short _clutBuffer[14][256];
extern int vs_audio_nextSfxChannelGroup1;
extern int vs_audio_nextSfxChannelGroup7E;
extern int vs_audio_nextSfxChannelGroup180;
extern int vs_audio_nextSfxChannelGroup200;
extern int vs_audio_nextSfxChannelGroupFF000;
extern int vs_audio_nextSfxChannelGroupF00000;
extern int vs_main_buttonsReleased;

#ifdef ROOD_PC
/* The load paths' state (host, not game state: a resumed save state is not in a load): 1 from a load's start (_loadBegin) until its end
 * (_loadEnd). While it runs and load_screen is auto, a wait for the next vertical blank (vs_main_gametimeUpdate(0): the game's
 * frame countdowns and its fixed waits) takes none: the loops run as often as before, so the game's counters are the same, they just
 * do not sleep. A load that has gone on for load_screen_delay is presented by the host (_loadHeld), with no field of the game's. */
extern int pc_load_screen_auto(void);
extern void pc_load_clock_begin(void); /* boot_sdk.c: the load's start, kept in the host (no wall-clock value on the game's stack) */
extern void pc_work_ticks_new_field(void); /* boot_runtime.c */
extern void pc_frame_kept_close(void); /* draw_items.c */
extern void pc_frame_boundary(void); /* draw_items.c */
extern void pc_audio_frame(void);       /* audio_libspu.c */
extern int pc_load_clock_due(void);   /* 1 when load_screen_delay has passed since it */
extern void pc_load_held_present(int picture); /* boot_runtime.c: the window's image while the load runs on */
void pc_load_mark(const char*); /* boot_sdk.c: the ROOD_LOAD_TRACE log */
static int _loadPhase __attribute__((section(".data.rood_host")));
static int _loadShown __attribute__((section(".data.rood_host")));
static int _loadSkipped __attribute__((section(".data.rood_host")));
static int _loadRoom __attribute__((section(".data.rood_host"))); /* 1: a room-to-room load (pc_room_load_begin): no picture, the screen stays black */
static void _loadHeld(void);
#endif

/* A program's start (TITLE, BATTLE, INITBTL, ENDING): its code and data are linked natively, so it is opened, not read; its
 * statics restart (the PS1 read its image over them). */
static void _openProgram(int asset)
{
    vs_main_openOverlay(asset);
    vs_main_wait();
}

static void _initScreen(int w, int h, int arg2 __attribute__((unused)),
    __attribute__((unused)) int arg3, __attribute__((unused)) int arg4,
    __attribute__((unused)) int arg5)
{
    vs_main_setDisplay(PC_FRAME_0, &(RECT) { 0, 0, w, h - 16 }, 224, 0);
}

vs_main_Frame vs_main_frames[2];

/* Both frame buffers for a width and height: each is drawn in and the other shown (the left half and the right of a double-width area). */
void vs_main_setFrames(int width, int height, int bg, int r, int g, int b)
{
    int i;
    for (i = 0; i < 2; ++i) {
        vs_main_Frame* f = &vs_main_frames[i];
        f->draw = i ? PC_FRAME_1 : PC_FRAME_0;
        f->disp = i ? PC_FRAME_0 : PC_FRAME_1;
        f->w = width;
        f->h = height - 16;
        f->bg = bg;
        f->tpage = 10;
        f->r = r;
        f->g = g;
        f->b = b;
    }
    pc_frames_reset(); /* (the buffers alone in use: what the title's frames took holds texture pages again) */
}

void vs_main_showFrame(int buffer)
{
    vs_main_Frame* f = &vs_main_frames[buffer];
    vs_main_setDisplay(f->disp, NULL, 224, 0);
    vs_main_setDrawArea(f->draw, NULL, f->tpage, f->bg, f->r, f->g, f->b);
}

RECT vs_main_drawPlace(int buffer)
{
    const vs_main_Frame* f = &vs_main_frames[buffer & 1];
    int local[4] = { 0, 0, f->w, f->h }, r[4] = { 0, 0, 0, 0 };
    pc_frames_place(f->draw, local, r);
    return (RECT) { r[0], r[1], r[2], r[3] };
}

#define IMG_W(header) (header.wLo + (header.wHi << 8))
#define IMG_H(header) (header.hLo + (header.hHi << 8))

#ifdef ROOD_PC
int pc_gim_text_loading_show(int w, int h);
#endif

void pc_load_mark(const char*);
static void _drawLoadingPicture(void);

#ifdef ROOD_PC
static void _loadBegin(void)
{
    _loadPhase = pc_load_screen_auto() ? 1 : 2; /* 2: load_screen always, only traced */
    _loadShown = 0;
    _loadSkipped = 0;
    _loadRoom = 0;
    pc_load_clock_begin();
}

/* A room change (battle_exec, after the screen transition has covered the screen, before the room is unloaded): the zone and room files, the
 * sound slots and the object-data queue's drain wait for vblanks as the PS1's reads did (about 22 vblanks per room entry). The same
 * load as the title's into the game: while it runs its waits are not slept (_loadSkipsVSync), it ends at the first field frame. Past
 * load_screen_delay the window presents at the waits (_loadHeld; the screen is still the transition's black: no picture). */
void pc_room_load_begin(void)
{
    _loadBegin();
    _loadRoom = 1;
    pc_load_mark("room load begin");
}

static void _loadEnd(int unmask)
{
    if (_loadPhase) {
        int was = _loadPhase;

        _loadPhase = 0;
        if (unmask && was == 1) {
            vs_main_setDisplayOn(1);
        }
        pc_load_mark(_loadRoom ? "room load ended" : "load ended");
    }
}

/* One wait for a vertical blank during a load: 1 when it is not slept. No wait is, however long the load takes on this machine: how many
 * vblanks a load takes is the game's state (its first frame's vsync, the sound's), so the host's clock never decides it. The count is a
 * guard against a loop that never ends. */
static int _loadSkipsVSync(void)
{
    if (++_loadSkipped > 2000) {
        return 0;
    }
    if (_loadRoom) {
        pc_audio_frame(); /* the field's sound as the vblank would have played it (field-clocked sound: recordings, no device; a device's thread runs on its own) */
    }
    pc_frame_kept_close(); /* the game frame closes at the wait, unslept: the draws at once kept as items drawn and given back (draw_items.c) */
    pc_work_ticks_new_field(); /* the vblank this wait stands for would have begun a new field's work budget (boot_runtime.c) */
    if (pc_load_clock_due()) {
        _loadHeld();
    }
    return 1;
}
#endif

extern void pc_vblank_wait(void);
#ifdef ROOD_PC
extern void pc_vsync_boundary(void) __attribute__((weak));
extern int pc_snapshot_enter_restored_phase(void) __attribute__((weak));
int vs_main_phaseFieldWait;
#endif

static void _waitPhaseField(void)
{
#ifdef ROOD_PC
    vs_main_phaseFieldWait = 1;
#endif
    pc_vblank_wait();
#ifdef ROOD_PC
    vs_main_phaseFieldWait = 0;
#endif
}
static int _loadingScreenFields;
static int _loadingScreenDrawPending;

static void _displayLoadingScreen(void)
{
    RECT rect;
    _loadingScreenFields = 0;
    _loadingScreenDrawPending = 0;
#ifdef ROOD_PC
    if (pc_load_screen_auto()) {
        /* load_screen auto: the screen is black (the title's fade ends there; a restart has blanked the display) and the picture waits for
         * load_screen_delay (_loadHeld). */
        _initScreen(0x140, 0xF0, vs_main_projectionDistance, 0, 0, 0);
        setRECT(&rect, 0, 0, 1024, 512);
        pc_surface_clear(&rect, 0, 0, 0);
        vs_main_setDisplayOn(0);
        _loadBegin();
        return;
    }
#endif
#ifdef ROOD_PC
    pc_load_mark("loading screen begin");
    _loadBegin();
#endif

    _initScreen(0x140, 0xF0, vs_main_projectionDistance, 0, 0, 0);
    setRECT(&rect, 0, 0, 1024, 512);
    pc_surface_clear(&rect, 0, 0, 0);
    vs_main_elapsedTicks();
    _loadingScreenFields = 2;
    _loadingScreenDrawPending = 1;
}

/* Let the root return to the host until the loading picture can be drawn. */
static int _finishLoadingScreen(void)
{
    if (_loadingScreenFields != 0) {
        --_loadingScreenFields;
        _waitPhaseField();
        return 0;
    }
    if (_loadingScreenDrawPending) {
        _loadingScreenDrawPending = 0;
        _drawLoadingPicture();
    }
    return 1;
}

/* NOW LOADING as a record the present pass draws (ui_damage.h pc_ui_loading), not an upload into both frame buffers: shown through the
 * load's vsyncs until the game draws its next frame. With the modern fonts and the player's NOWLOADING text pack its lines are text
 * (pc/src/gim_text.cpp); else the picture's own texels. */
static void _setLoadingPicture(void)
{
    if (!pc_gim_text_loading_show(IMG_W(_nowLoading_header), IMG_H(_nowLoading_header))) {
        static pc_ui_loading picture __attribute__((section(".data.rood_host")));
        const int w = IMG_W(_nowLoading_header), h = IMG_H(_nowLoading_header);
        picture = (pc_ui_loading) { .x = (320 - w) / 2, .y = (224 - h) / 2, .w = w, .h = h };
        if (w * h > PC_UI_LOADING_TEXELS)
            picture.w = 0;
        else
            memcpy(picture.texel, (const char*)&_nowLoading_header + sizeof _nowLoading_header, (size_t)(w * h) * sizeof picture.texel[0]);
        pc_loading_screen_show(&picture, NULL);
    }
}

static void _drawLoadingPicture(void)
{
    _setLoadingPicture();
    vs_main_setDisplayOn(1);
    pc_load_mark("loading screen drawn");
}

#ifdef ROOD_PC
/* A wait of a load that has outlasted load_screen_delay: the window's image (NOW LOADING; a room change stays black) and its events, the
 * host's alone. The game's display, its fields and its texture memory stay as they are. */
static void _loadHeld(void)
{
    if (!_loadShown) {
        _loadShown = 1;
        if (!_loadRoom) {
            _setLoadingPicture();
        }
        pc_load_mark(_loadRoom ? "room load held (delay)" : "loading screen shown (delay)");
    }
    pc_load_held_present(!_loadRoom);
}
#endif

#ifdef ROOD_PC
/* Subtract from the frame buffer so the last visible image fades without
 * a redraw. The reset program advances this once per requested field. */
static void _drawResetFade(void)
{
    int first = vs_now_begin();
    vs_now_tile(vs_getTpage(0, 0, direct16Bit, semiTransparencySubtract, ditheringOff), 1,
        vs_getRGB0(primTileSemiTrans, 24, 24, 24), vs_getXY(0, 0), vs_getWH(640, 224));
    vs_now_end(first);
    pc_screen_fade_step(24, 0);
}
#endif

/* The title, battle and ending run one after the other from vs_main_exec.
 * Leaving one for the other happens from deep inside the program that runs (a soft reset in a menu, the ending, a load from the
 * game-over menu), so the way out is a jump to the loop's frame: _phase names the program to run next. */
enum { _phaseTitle, _phaseGame, _phaseEnding, _phaseReset, _phaseTitleLoad, _phaseBattleLoad,
    _phaseTitleRun, _phaseTitleOverlay, _phaseBattleOverlay, _phaseBattleInitOverlay, _phaseEndingOverlay };
static void* _phaseJump[5]; /* __builtin_setjmp's buffer: the SDK's jmp_buf is smaller */
static int _phase;
static int _jumpToBattleLoad;
#ifdef ROOD_PC
/* The battle's field continuation is part of the saved game state. */
int vs_battle_execPhase;
int vs_battle_fieldsRemaining;
int vs_field_unloadFadeBuffers;
int vs_field_pendingZoneMusicId;
int vs_field_pendingZoneMusicSlot;
int vs_field_roomScriptSetup;
int vs_field_spawnSlots[16];
u_char vs_field_spawnPlacement[4];
u_short vs_field_spawnParam;
int vs_field_spawnIndex;
int vs_field_pendingEnemySlot;
vs_battle_actor* vs_field_pendingRoomObject;
vs_battle_actor* vs_actors_pendingSpawn;
int vs_actors_spawnLoadPhase;
int vs_battle_skipCameraUpdate;
func_8006EBF8_t vs_battle_lastActorPlacement;
#endif
/* ui/menu_bridge.c: the modern menus end a session the jump leaves behind; weapon_slots.c forgets the battle it was in. */
extern void pc_ui_menu_reset(void) __attribute__((weak));
/* room_catalog.c: the Room Browser's warp belongs to the game being left: both programs replace the game's state (the title,
 * then New Game or Continue; MENU7's load after a game over enters the game). */
extern void pc_room_warp_reset(void) __attribute__((weak));
/* fast_travel.c: the old game's room and actors are stale until a room loads (the RPC report reads none meanwhile) */
extern void pc_fast_travel_reset(void) __attribute__((weak));
extern void pc_save_safe_reset(void) __attribute__((weak)); /* save_safe.c: no room to save in until one loads */
/* ui/workshop_screen.c: a plugin's workshop screen (Setup > Combine) ends with the menu it was in: a soft reset never reaches MENUC's state 11 */
extern void pc_ws_screen_close(void) __attribute__((weak));
/* boot_runtime.c, saved in save states: what the game is in (1 the title), for host features that only belong in play. */
extern int pc_game_phase;
static void _enterPhase(int phase)
{
    if (phase == _phaseTitle)
        pc_game_phase = 1;
    if (pc_ui_menu_reset)
        pc_ui_menu_reset();
    if (pc_room_warp_reset)
        pc_room_warp_reset();
    if (pc_fast_travel_reset)
        pc_fast_travel_reset();
    if (pc_save_safe_reset)
        pc_save_safe_reset();
    if (pc_ws_screen_close)
        pc_ws_screen_close();
#ifdef ROOD_PC
    vs_battle_execPhase = 0;
#endif
    _phase = phase;
    __builtin_longjmp(_phaseJump, 1);
}

static void _tearDownForReset(void)
{
#ifdef ROOD_PC
    pc_load_mark("resetGame");
#endif
    vs_main_setDisplayOn(0);
    pc_xa_stream_stop();
    _padSetActData(0, 0, 0);
    _padSetActData(0, 1, 0);
    vs_main_padConnect();
    TeardownSound();
    SpuQuit();
}

#ifdef ROOD_PC
enum resetPhase { _resetFade, _resetTearDown, _resetFinish };
static enum resetPhase _resetPhase;
static int _resetFadeDraws;
static int _resetFieldsRemaining;

void vs_main_resetGame(void)
{
    if (pc_load_screen_auto() && _inGame) {
        vs_main_setDrawArea(PC_FRAME_0, &(RECT) { 0, 0, 640, 224 }, 10, 0, 0, 0, 0);
        _resetPhase = _resetFade;
        _resetFadeDraws = 12;
        vs_main_elapsedTicks();
        _resetFieldsRemaining = 1;
    } else {
        _resetPhase = _resetTearDown;
        _resetFieldsRemaining = 0;
    }
    _phase = _phaseReset;
    __builtin_longjmp(_phaseJump, 1);
}

static void _runReset(void)
{
    for (;;) {
        if (_resetFieldsRemaining > 0) {
            --_resetFieldsRemaining;
            _waitPhaseField();
            return;
        }

        switch (_resetPhase) {
        case _resetFade:
            _drawResetFade();
            vs_main_elapsedTicks();
            _resetFieldsRemaining = 1;
            if (--_resetFadeDraws == 0)
                _resetPhase = _resetTearDown;
            break;
        case _resetTearDown:
            _tearDownForReset();
            if (!pc_load_screen_auto()) {
                vs_main_elapsedTicks();
                _resetFieldsRemaining = 10;
            }
            _resetPhase = _resetFinish;
            break;
        case _resetFinish:
            pc_load_mark("resetGame after VSync10");
            _enterPhase(_phaseTitle);
            break;
        }
    }
}
#endif

void vs_main_jumpToBattle(void)
{
#ifdef ROOD_PC
    pc_load_mark("jumpToBattle");
#endif
    vs_main_setDisplayOn(0);
    _padSetActData(0, 0, 0);
    _padSetActData(0, 1, 0);
    vs_main_padConnect();
    vs_audio_controlStopAllMusic();
    vs_audio_controlStopSceneSoundEffects();
    vs_audio_playbackInvalidateSavedMusicId();
    vs_audio_samplesClearMusicBankIds();
    _displayLoadingScreen();
    _jumpToBattleLoad = 1;
    _phase = _phaseBattleLoad;
    __builtin_longjmp(_phaseJump, 1);
}

void vs_main_showEndingAndReturnToTitle(void)
{
    _inGame = 0;
    vs_main_setDisplayOn(0);
    _padSetActData(0, 0, 0);
    _padSetActData(0, 1, 0);
    vs_main_padConnect();
    vs_audio_controlStopAllMusic();
    vs_audio_controlStopSceneSoundEffects();
    vs_save_captureAshleySnapshot();
    _phase = _phaseEndingOverlay;
    __builtin_longjmp(_phaseJump, 1);
}

static void _runEnding(void)
{
    if (vs_ending_exec()) {
        _waitPhaseField();
        return;
    }
    vs_main_setDisplayOn(0);
    _padSetActData(0, 0, 0);
    _padSetActData(0, 1, 0);
    vs_main_padConnect();
    TeardownSound();
    SpuQuit();
    vs_main_saveGameClearData = 1;
    _enterPhase(_phaseTitle);
}

#ifdef ROOD_PC
/* The synchronous and field-based waits use the same load-screen policy. */
static int _gametimeUsesVSync(int vsync)
{
    if (_loadPhase) {
        if (vsync != 0) { /* the game's own frames begin: the load is over */
            _loadEnd(1);
        } else if (_loadPhase == 1 && _loadSkipsVSync()) {
            return 0;
        }
    }
    return 1;
}

__attribute__((noinline)) static int _gametimeVSync(int vsync)
{
    return _gametimeUsesVSync(vsync) ? vs_main_waitFrames(vsync) : vs_main_frameCount();
}

/* The field dispatcher only needs the wait length. Sample the budget at
 * the same point as a synchronous wait, even though its result is unused. */
int vs_main_beginGametimeFieldWait(int vsync)
{
    if (!_gametimeUsesVSync(vsync) || vsync < 0)
        return 0;
    vs_main_elapsedTicks();
    if (vsync == 1)
        return 0;
    return vsync > 1 ? vsync : 1;
}
#endif

void vs_main_endGametimeFieldWait(void)
{
    _processCdQueue();

    if (vs_main_gametime.t.h >= 100) {
        return;
    }

    vs_main_gametime.t.f += vs_gametime_tickspeed;

    if (vs_main_gametime.t.f < 60) {
        return;
    }

    vs_main_gametime.t.f = 0;

    if (++vs_main_gametime.t.s < 60) {
        return;
    }

    vs_main_gametime.t.s = 0;

    if (++vs_main_gametime.t.m < 60) {
        return;
    }

    vs_main_gametime.t.m = 0;

    if (++vs_main_gametime.t.h >= 100) {
        vs_main_gametime.t.h = 100;
    }
}

int vs_main_gametimeUpdate(int vsync)
{
    int vs = _gametimeVSync(vsync);
    vs_main_endGametimeFieldWait();
    return vs;
}

static void _gpuSyncVoidCallback(void) { }


static void _nop0(void) { }

static void _nop1(void) { }

static void _mainNop2(void) { }

static void _nop3(void) { }

static void _initRand(void)
{
    int i;

    vs_main_seedRandom(1);

    for (i = 0; i < (int)(sizeof randArr / sizeof randArr[0]); ++i) {
        randArr[i] = vs_main_nextRandom15();
    }
    randIndex = (sizeof randArr / sizeof randArr[0]) - 1;
}

int vs_main_getRand(int max)
{
    const int sampleRange = 0x8000;
    int slot = randArr[randIndex] * (int)(sizeof randArr / sizeof randArr[0]);
    randIndex = slot / sampleRange;

    int value = sampleRange - 1 - randArr[randIndex];
    randArr[randIndex] = vs_main_nextRandom15();

    return value * max / sampleRange;
}

int vs_main_getRandSmoothed(int arg0)
{
    return (vs_main_getRand(arg0) + vs_main_getRand(arg0) + vs_main_getRand(arg0)
               + vs_main_getRand(arg0) + vs_main_getRand(arg0) + vs_main_getRand(arg0)
               + vs_main_getRand(arg0) + vs_main_getRand(arg0) + vs_main_getRand(arg0)
               + vs_main_getRand(arg0) + vs_main_getRand(arg0) + vs_main_getRand(arg0))
         / 12;
}

static void _sysInit(void)
{
    vs_main_setDisplayOn(0);
    _padSetActData(0, 0, 0);
    _padSetActData(0, 1, 0);
    vs_main_padDisconnectAll();
    vs_main_resetPadAct();
    SsUtReverbOff();
    _initRand();
    _resetEnabled = 1;
    vs_main_saveGameClearData = 0;
}

static void _sysReinit(void)
{
    int i;
    RECT rect0 __attribute__((unused));
    RECT rect1 __attribute__((unused)) = { .x = 819, .y = 819, .w = 819, .h = 0 };
    SsUtReverbOn();
    vs_gte_reset_projection();
    vs_main_initHeap();
    _initCdQueue();
#ifdef ROOD_PC
    pc_load_mark("before diskReset");
#endif
    _diskReset();
#ifdef ROOD_PC
    pc_load_mark("diskReset done");
#endif
    _loadMenuSound();
#ifdef ROOD_PC
    pc_load_mark("menu sound loaded");
#endif
    vs_main_resetPadAct();
    _inGame = 0;
    vs_main_padDisconnectAll();

    for (i = 31; i >= 0; --i) {
        _buttonHeldFrameCount[i] = 0;
    }
    vs_main_gametime.t.h = 0;
    vs_main_gametime.t.m = 0;
    vs_main_gametime.t.s = 0;
    vs_main_gametime.t.f = 0;
    vs_state_ashleySnapshot.stats.isPending = 0;
}

/* The title program: start-up, the title, then the game's files; the game runs next. */
static void _beginTitleLoad(void)
{
    RECT rect = { .x = 0, .y = 0, .w = 1024, .h = 512 };
    pc_load_mark("execTitle");
    pc_surface_clear(&rect, 0, 0, 0);
    _displayLoadingScreen();
    _phase = _phaseTitleLoad;
}

static void _finishTitleLoad(void)
{
    if (!_finishLoadingScreen())
        return;
    _sysReinit();
    pc_load_mark("sysReinit done");
    _phase = _phaseTitleOverlay;
}

static void _finishTitleOverlay(void)
{
    _openProgram(VS_TITLE_PRG_ASSET);
    _loadEnd(0);
    pc_load_mark("title prg loaded");
    {
        extern int pc_load_watch;
        pc_load_watch = 4;
    }
    vs_title_begin();
    _phase = _phaseTitleRun;
}

static void _runTitle(void)
{
    if (!vs_title_exec(&vs_main_startState)) {
        _waitPhaseField();
        return;
    }
    {
        /* The cutscene viewer: New Game into a story scene (pc/src/story_boot.c). */
        extern void pc_story_title_exit(int) __attribute__((weak));
        if (pc_story_title_exit) {
            pc_story_title_exit(vs_main_startState);
        }
    }
    vs_main_saveGameClearData = 0;
    pc_load_mark("title left");
    _displayLoadingScreen();
    _jumpToBattleLoad = 0;
    _phase = _phaseBattleLoad;
}

static void _runBattleLoad(void)
{
    if (!_finishLoadingScreen())
        return;
    _phase = _phaseBattleOverlay;
}

static void _runBattleOverlay(void)
{
    _openProgram(VS_BATTLE_PRG_ASSET);
    _phase = _phaseBattleInitOverlay;
}

static void _runBattleInitOverlay(void)
{
    _openProgram(VS_INITBTL_PRG_ASSET);
    if (_jumpToBattleLoad) {
        pc_load_mark("jumpToBattle loaded");
        vs_main_startState = 1;
        _enterPhase(_phaseGame);
    }
    pc_load_mark("battle prg loaded");
    {
        extern int pc_load_watch;
        pc_load_watch = 4;
    }
    _inGame = 1;
    _phase = _phaseGame;
}

/* The game program: runs until the game ends (it is left by _enterPhase otherwise). */
static void _runGame(void)
{
    vs_battle_exec();
#ifdef ROOD_PC
    if (vs_battle_execPhase != 0) {
        _waitPhaseField();
        return;
    }
#endif
    vs_main_setDisplayOn(0);
    vs_main_stopMusic();
    _phase = -1;
}

#ifdef ROOD_PC
__attribute__((noinline)) void pc_main_run_phases(int resume)
#else
static void pc_main_run_phases(int resume)
#endif
{
    /* Where _enterPhase lands: the frames of the program that was running are dropped, the next one starts from here. */
#ifdef ROOD_PC
    if (__builtin_setjmp(_phaseJump) == 0 && resume) {
        pc_vsync_boundary();
        vs_main_phaseFieldWait = 0;
    }
    /* (a jump ends the game frame it left: its draws at once kept as items are drawn and given back, draw_items.c) */
    pc_frame_kept_close();
    pc_frame_boundary();
#else
    (void)resume;
    __builtin_setjmp(_phaseJump);
#endif
    while (_phase >= 0) {
        if (_phase == _phaseTitle)
            _beginTitleLoad();
        else if (_phase == _phaseTitleLoad)
            _finishTitleLoad();
        else if (_phase == _phaseTitleOverlay)
            _finishTitleOverlay();
        else if (_phase == _phaseTitleRun)
            _runTitle();
        else if (_phase == _phaseBattleLoad)
            _runBattleLoad();
        else if (_phase == _phaseBattleOverlay)
            _runBattleOverlay();
        else if (_phase == _phaseBattleInitOverlay)
            _runBattleInitOverlay();
        else if (_phase == _phaseEndingOverlay) {
            _openProgram(VS_ENDING_PRG_ASSET);
            _phase = _phaseEnding;
        } else if (_phase == _phaseEnding)
            _runEnding();
#ifdef ROOD_PC
        else if (_phase == _phaseReset)
            _runReset();
#endif
        else
            _runGame();
    }
}

void vs_main_exec(void)
{
    int resume = 0;
#ifdef ROOD_PC
    if (pc_snapshot_enter_restored_phase)
        resume = pc_snapshot_enter_restored_phase();
#endif
    if (!resume) {
        _sysInit();
        _phase = _phaseTitle;
    }
    pc_main_run_phases(resume);
}

#ifdef ROOD_PC
void* pc_field_phase_jump(unsigned* bytes)
{
    *bytes = sizeof _phaseJump;
    return _phaseJump;
}
#endif

void vs_main_wait(void) { }

void vs_main_enableReset(int enable) { _resetEnabled = enable; }

void vs_save_markAshleySnapshotValid(void) { vs_state_ashleySnapshot.stats.isPending = 1; }

void vs_save_captureAshleySnapshot(void)
{
    func_8006EBF8_t sp10;
    int j;
    int i;
    int var_s1;
    int var_t3;
    int new_var;
    int var_t4;
    signed char actionsLearned;
    vs_battle_actor2* temp_t0;
    vs_state_AshleySnapshot* temp_t5;
    int v0;
    int v0_2;
    int v1;
    int v1_2;

    vs_state_savedEntryDoor = vs_field_pendingDestinationDoor;
    vs_actors_actorPlacement(0, &sp10);

    vs_state_savedEntryDoor.entryTileX = sp10.location.packedTile.fields.tileX;
    vs_state_savedEntryDoor.entryWord.entry.entryTileZ = sp10.location.packedTile.fields.tileZ;
    vs_state_savedEntryDoor.tileLocation.entrySurface = sp10.location.packedTile.fields.tileLayer;
    vs_state_savedEntryDoor.entryFacing = sp10.location.packedTile.fields.facing >> 6;
    vs_state_savedEntryDoor.entryWord.entry.sceneId = _zoneContext.currentSceneId & 0x3FF;

    for (var_s1 = 0; var_s1 < 32; ++var_s1) {
        for (actionsLearned = 0, i = 0; i < 8; ++i) {
            actionsLearned =
                (*(int*)&actionsLearned * 2) | vs_main_actions[var_s1 * 8 + i].unlocked;
        }
        vs_main_actionsLearned[var_s1] = actionsLearned;
    }
    temp_t0 = vs_battle_actorStats(vs_battle_characterState);
    temp_t5 = &vs_state_ashleySnapshot;
    temp_t5->stats.currentHP = temp_t0->currentHP;
    temp_t5->stats.maxHP = temp_t0->maxHP;
    temp_t5->stats.currentMP = temp_t0->currentMP;
    temp_t5->stats.maxMP = temp_t0->maxMP;
    temp_t5->stats.strength = temp_t0->strength;
    temp_t5->stats.totalStrength = temp_t0->totalStrength;
    temp_t5->stats.intelligence = temp_t0->intelligence;
    temp_t5->stats.totalIntelligence = temp_t0->totalIntelligence;
    temp_t5->stats.agility = temp_t0->agility;
    temp_t5->stats.totalAgility = temp_t0->totalAgility;
    temp_t5->stats.risk = temp_t0->risk;
    temp_t5->stats.flags = temp_t0->actionRecoveryTimer;
    temp_t5->stats.statuses = temp_t0->statuses;

    for (i = 0; i < 8; ++i) {
        temp_t5->stats.statusTimers[i] = temp_t0->statusTimers[i];
    }

    var_t4 = 0;
    var_t3 = 0;

    for (i = 0; i < 6; ++i) {
        temp_t5->stats.limbs[i].hp = temp_t0->limbs[i].hp;
        temp_t5->stats.limbs[i].maxHp = temp_t0->limbs[i].maxHp;

        for (j = 0; j < 4; ++j) {
            temp_t5->stats.limbs[i].types[j] = temp_t0->limbs[i].types[j];
        }

        for (j = 0; j < 8; ++j) {
            temp_t5->stats.limbs[i].affinities[j] = temp_t0->limbs[i].affinities[j];
        }
    }

    temp_t5->stats.weaponDrawn = vs_battle_characterState->weaponDrawn;
    temp_t5->stats.cameraPitch = vs_battle_cameraCurrentSpherical.delta.pitch;
    temp_t5->stats.cameraDistance = vs_battle_cameraCurrentSpherical.initialDistance;

    for (var_s1 = 0; var_s1 < 16; ++var_s1) {
        vs_actors_rememberEnemy(var_s1, 0);
    }
    vs_battle_setDoorEntered();
}

/* The pad is the host's snapshot (vs_main_padInput, written at each vertical blank: pad_input.h). A disconnect leaves the port's rumble to be
 * cleared the next time the pad is polled, as a pad that connects again starts with its motors off. */
vs_main_PadInput vs_main_padInput[2];

void vs_main_padDisconnectAll(void) { vs_main_padInput[0].resetPending = 1; }

/* The buttons held (a bit per button), 0 without a pad. The host's pad is the first port; nothing connects the second. */
int vs_main_readPad(void) { return vs_main_padInput[0].connected ? vs_main_padInput[0].buttons : 0; }

/* The pad's rumble clears once after a disconnect. */
void vs_main_padConnect(void)
{
    vs_main_PadInput* pad = &vs_main_padInput[0];

    if (pad->resetPending && pad->connected) {
        pad->smallMotor = 0;
        pad->largeMotor = 0;
        pad->resetPending = 0;
    }
}

static void _padSetActData(int port, int pos, int val)
{
    if (pos != 0) {
        vs_main_padInput[port].largeMotor = val;
    } else {
        vs_main_padInput[port].smallMotor = val;
    }
}

int vs_input_startVibrationPattern(char* arg0, u_int arg1, int arg2)
{
    int i;
    int ret = 0;

    if (arg1 == 0xFF) {
        for (i = 0; i < 2; ++i) {
            if (_padAct[i].active == 0) {
                ret = i + 1;
                break;
            }
        }
    } else if ((arg1 - 1) < 2) {
        ret = arg1;
    }

    if (ret != 0) {
        i = ret - 1;
        _padAct[i].pattern = arg0;
        _padAct[i].smallMotorCursor = 1;
        _padAct[i + 1].mixedLevels[0] = *arg0;
        _padAct[i + 1].mixedLevels[1] = 0;
        _padAct[i].smallMotorTicks = 0;
        _padAct[i].largeMotor.level = 0;
        _padAct[i].smallMotor.level = 0;
        _padAct[i].active = 1;
        _padAct[i].ownerTag = arg2;
        return ret;
    }
    return 0;
}

static int vs_input_clearVibrationSlot(int arg0)
{
    int i = arg0 - 1;
    _padAct[i].largeMotor.level = 0;
    _padAct[i].smallMotor.level = 0;
    _padAct[i].pattern = 0;
    _padAct[i].active = 0;

    return arg0;
}

int vs_input_stopVibrationPatterns(u_int arg0, int arg1)
{
    int i;
    if (arg0 - 1 < 2) {
        return vs_input_clearVibrationSlot(arg0);
    }
    if (arg0 != 0) {
        return 0;
    }
    if (arg1 != 0) {
        for (i = 0; i < 2; ++i) {
            if (_padAct[i].ownerTag == arg1) {
                vs_input_clearVibrationSlot(i + 1);
            }
        }
    } else {
        for (i = 0; i < 2;) {
            vs_input_clearVibrationSlot(++i);
        }
    }
    return 1;
}

static int vs_input_pauseVibrationSlot(int arg0)
{
    int v0 = arg0 - 1;
    _padAct[v0].active = 0;
    return arg0;
}

static int vs_input_pauseVibrationPatterns(int arg0)
{
    int i;

    if ((arg0 - 1u) < 2) {
        return vs_input_pauseVibrationSlot(arg0);
    }

    if (arg0 != 0) {
        return 0;
    }

    for (i = 0; i < 2;) {
        vs_input_pauseVibrationSlot(++i);
    }

    return 1;
}

static int vs_input_resumeVibrationSlot(int arg0)
{
    int v0 = arg0 - 1;
    _padAct[v0].active = 1;
    return arg0;
}

static int vs_input_resumeVibrationPatterns(int arg0)
{
    int i;

    if ((arg0 - 1u) < 2) {
        return vs_input_resumeVibrationSlot(arg0);
    }

    if (arg0 != 0) {
        return 0;
    }

    for (i = 0; i < 2;) {
        vs_input_resumeVibrationSlot(++i);
    }

    return 1;
}

void vs_main_resetPadAct(void)
{
    int i;

    vs_main_padDisconnectAll();

    for (i = 0; i < 2; ++i) {
        _padAct[i].pattern = NULL;
        _padAct[i].largeMotor.level = 0;
        _padAct[i].smallMotor.level = 0;
        _padAct[i].active = 0;
    }
}

static inline int _abs2(int arg) { return arg < 0 ? arg += 0xFF : arg; }

void vs_main_setVibrateParams(void)
{
    int i;
    int j;
    char* temp_t1;

    _padAct[0].mixedLevels[1] = 0;
    _padAct[0].mixedLevels[0] = 0;

    for (j = 0; j < 2; ++j) {
        if (_padAct[j].active == 0) {
            continue;
        }

        temp_t1 = _padAct[j].pattern;

        if (temp_t1 != 0) {
            for (i = 0; i < 2; ++i) {
                padMotorLevel_t* motor = i == 0 ? &_padAct[j].smallMotor : &_padAct[j].largeMotor;
                int* cursor = i == 0 ? &_padAct[j].smallMotorCursor : &_padAct[j + 1].mixedLevels[0];
                int* ticks = i == 0 ? &_padAct[j].smallMotorTicks : &_padAct[j + 1].mixedLevels[1];
                if (*ticks == 0) {
                    int cursorOffset = *cursor;
                    *ticks = temp_t1[cursorOffset++];
                    motor->level = motor->targetLevel = temp_t1[cursorOffset++] << 8;
                    if (*ticks == 0) {
                        motor->level = 0;
                        motor->active = 0;
                    } else {
                        motor->targetLevel = temp_t1[cursorOffset + 1] << 8;
                        if (i != 0) {
                            motor->levelStep = ((motor->targetLevel - motor->level) / *ticks);
                        } else {
                            motor->levelStep = 0;
                        }
                        motor->active = 1;
                        *cursor += 2;
                    }
                }
                if (*ticks != 0) {
                    motor->level += motor->levelStep;
                    *ticks -= 1;
                } else {
                    motor->level = motor->targetLevel;
                }

                _padAct[0].mixedLevels[i] += motor->level;
                if (_padAct[0].mixedLevels[i] > 0xFF00) {
                    _padAct[0].mixedLevels[i] = 0xFF00;
                } else if (_padAct[0].mixedLevels[i] < 0) {
                    _padAct[0].mixedLevels[i] = 0;
                }
            }
            _padAct[j].active = _padAct[j].smallMotor.active | _padAct[j].largeMotor.active;
            if (_padAct[j].active == 0) {
                _padAct[j].pattern = 0;
            }
            continue;
        }
        _padAct[j].active = 0;
    }

    if (vs_main_settings.vibrationOn != 0) {
        _padSetActData(0, 0, _abs2(_padAct[0].mixedLevels[0]) >> 8);
        _padSetActData(0, 1, _abs2(_padAct[0].mixedLevels[1]) >> 8);
    }
}

void vs_input_playVibrationPreset(int arg0)
{
    int new_var4;
    int new_var;
    int new_var3;
    int new_var2;

    if (arg0 < vs_input_vibrationPresets[0]) {
        new_var = 5;
        new_var3 = 4;
        new_var4 = 6;
        new_var2 = 7;
        vs_input_startVibrationPattern(&vs_input_vibrationPresets[(&vs_input_vibrationPresets[arg0 * new_var3])[new_var3]
                                  + ((&vs_input_vibrationPresets[arg0 * new_var3])[new_var] << 8)
                                  + ((&vs_input_vibrationPresets[arg0 * new_var3])[new_var4] << 16)
                                  + ((&vs_input_vibrationPresets[arg0 * new_var3])[new_var2] << 24)],
            0xFF, 0x80);
    }
}

int vs_main_processPadState(void)
{
    int dummy[2] __attribute__((unused));
    int i;
    u_int btnState;

    vs_main_buttonsState = vs_main_readPad();
    vs_main_padConnect();
    /* The PS1 analog pad's sticks (the host's analog walking and camera stick replace them: pad_input.h); the sphere's and MENU4's
     * readers see them centred until D23. */
    vs_main_stickPosBuf = (vs_main_stickPos) { 128, 128, 128, 128 };

    vs_main_buttonsPressed.all = ~vs_main_buttonsPreviousState & vs_main_buttonsState;
    vs_main_buttonsReleased = vs_main_buttonsPreviousState & ~vs_main_buttonsState;
    vs_main_buttonsPreviousState = vs_main_buttonsState;

    btnState = vs_main_buttonsState;
    for (i = 0; i < 32; ++i, btnState >>= 1) {
        if (btnState & 1) {
            _buttonHeldFrameCount[i] += vs_gametime_tickspeed;
        } else {
            _buttonHeldFrameCount[i] = 0;
        }
    }

    vs_main_buttonRepeat = vs_main_buttonsPressed.all;

    for (i = 0; i < 32; ++i) {
        if ((_buttonHeldFrameCount[i] >= 20) && !((_buttonHeldFrameCount[i] - 20) & 3)) {
            vs_main_buttonRepeat |= 1 << i;
        }
    }

#define VS_RESET (PAD_START | PAD_SELECT | PAD_R1 | PAD_R2 | PAD_L1 | PAD_L2)

#ifdef ROOD_PC
    /* Quit to title (pc/src/quit_options.c): the soft reset below, taken where it is
     * taken. */
    {
        extern int pc_quit_title_poll(void);
        if ((_resetEnabled != 0) && pc_quit_title_poll()) {
            vs_main_settings.monoSound = 0;
            vs_main_settings.vibrationOn = 1;
            vs_main_resetGame();
        }
    }
#endif

    if ((_resetEnabled != 0) && ((vs_main_buttonsPreviousState & VS_RESET) == VS_RESET)
        && (vs_main_buttonsPressed.all & VS_RESET)) {
        vs_main_settings.monoSound = 0;
        vs_main_settings.vibrationOn = 1;
        vs_main_resetGame();
    }

#undef VS_RESET

    return 1;
}

/* ROOD_HEAP_CHECK=1 (a developer setting): every free first checks that its block is one the heap handed out and still
 * holds, and stops the game at the first that is not, naming the block and the code that freed it (pc/tools/where.sh
 * resolves the address). A block freed twice otherwise goes back on the free list a second time, perhaps after it was
 * handed out again, and the list breaks far from the cause. */
extern char* getenv(const char*);

static void heap_check_stop(const char* what, const void* block, const void* caller)
{
    char text[160];
    int n = 0;
    for (const char* c = what; *c; c++) {
        text[n++] = *c;
    }
    for (int k = 0; k < 2; k++) {
        const char* label = k == 0 ? " (block 0x" : ", freed from 0x";
        for (const char* c = label; *c; c++) {
            text[n++] = *c;
        }
        unsigned long long value = (unsigned long long)(__UINTPTR_TYPE__)(k == 0 ? block : caller);
        for (int shift = 60; shift >= 0; shift -= 4) {
            text[n++] = "0123456789abcdef"[(value >> shift) & 15];
        }
    }
    text[n++] = ')';
    text[n] = 0;
    pc_unimplemented(text);
}

/* ROOD_HEAP_KIND_SCAN=1 (a developer setting, for the heap census's tests): every free first shows the block to the
 * census (snapshot.c pc_snapshot_heap_block_freed), which looks for an address in a block whose kind holds none, so a
 * block a call takes and frees again is tested too. */
static int heap_scan_enabled(void)
{
    static int enabled __attribute__((section(".data.rood_host"))) = -1;
    if (enabled < 0) {
        const char* v = getenv("ROOD_HEAP_KIND_SCAN");
        enabled = v && *v && *v != '0';
    }
    return enabled;
}

static void heap_scan_free(vs_main_HeapHeader* target)
{
    extern void pc_snapshot_heap_block_freed(const void* block, unsigned bytes, unsigned kind) __attribute__((weak));
    if (heap_scan_enabled() && pc_snapshot_heap_block_freed)
        pc_snapshot_heap_block_freed(target + 1, (target->blockSz - 1) * VS_HEAP_UNIT, target->kind);
}

static void heap_check_free(vs_main_HeapHeader* target, const void* caller)
{
    static int enabled __attribute__((section(".data.rood_host"))) = -1;
    if (enabled < 0) {
        const char* v = getenv("ROOD_HEAP_CHECK");
        enabled = v && *v && *v != '0';
    }
    if (!enabled) {
        return;
    }
    vs_main_HeapHeader* b = (vs_main_HeapHeader*)ROOD_HEAP_BASE;
    vs_main_HeapHeader* end = b + vs_main_heapCapacity / VS_HEAP_UNIT;
    while (b < target && b->blockSz && b + b->blockSz <= end) {
        b += b->blockSz;
    }
    if (b != target) {
        heap_check_stop("heap check: a free of a block the heap did not hand out", target + 1, caller);
    }
    for (vs_main_HeapHeader* f = heapA.next; f != &heapA; f = f->next) {
        if (f == target) {
            heap_check_stop("heap check: a free of a block that is already free", target + 1, caller);
        }
        if (f->kind != VS_HEAP_KIND_none) { /* (a free, a split and a merge leave a free block none) */
            heap_check_stop("heap check: a free block with a kind", f + 1, caller);
        }
    }
}

void vs_main_freeHeapR(void* block)
{
    heap_check_free((vs_main_HeapHeader*)block - 1, __builtin_return_address(0));
    vs_main_HeapHeader* var_a1 = heapA.prev;
    vs_main_HeapHeader* target = (vs_main_HeapHeader*)block - 1;
    heap_scan_free(target);
    target->kind = VS_HEAP_KIND_none; /* (a free block holds nothing) */

    for (; var_a1 >= target || target >= var_a1->next;
        var_a1 = var_a1->prev) {
        if (var_a1 >= var_a1->next
            && ((var_a1 < target) || (target < var_a1->next))) {
            break;
        }
    }

    if ((target + target->blockSz) == var_a1->next) {
        target->blockSz += var_a1->next->blockSz;
        target->next = var_a1->next->next;
        target->next->prev = target;
    } else {
        target->next = var_a1->next;
        target->next->prev = target;
    }

    if ((var_a1 + var_a1->blockSz) == target) {
        var_a1->blockSz += target->blockSz;
        var_a1->next = target->next;
        var_a1->next->prev = var_a1;
        return;
    }
    var_a1->next = target;
    target->prev = var_a1;
}

void vs_main_freeHeap(void* block)
{
    heap_check_free((vs_main_HeapHeader*)block - 1, __builtin_return_address(0));
    vs_main_HeapHeader* var_a1 = heapA.next;
    vs_main_HeapHeader* target = (vs_main_HeapHeader*)block - 1;
    heap_scan_free(target);
    target->kind = VS_HEAP_KIND_none; /* (a free block holds nothing) */

    for (; var_a1 >= target || target >= var_a1->next;
        var_a1 = var_a1->next) {
        if (var_a1 >= var_a1->next
            && ((var_a1 < target) || (target < var_a1->next))) {
            break;
        }
    }

    if ((target + target->blockSz) == var_a1->next) {
        target->blockSz += var_a1->next->blockSz;
        target->next = var_a1->next->next;
        target->next->prev = target;
    } else {
        target->next = var_a1->next;
        target->next->prev = target;
    }

    if ((var_a1 + var_a1->blockSz) == target) {
        var_a1->blockSz += target->blockSz;
        var_a1->next = target->next;
        var_a1->next->prev = var_a1;
        return;
    }
    var_a1->next = target;
    target->prev = var_a1;
}

/* Blocks start zeroed. The game has reads of memory it never wrote (spell particles among them), so on the
 * original heap their result depended on the block's old contents and placement. A handed-out block's header keeps
 * only its size: its list links were the free list's places, which nothing reads until the block is freed and relinked
 * (and some owners write over them), so they go too, and no saved block holds an old address. Its last word goes as well:
 * a header cut from a free block's tail lies in that block's payload, which a save state holds as zero, so a resumed game
 * would hold zero there where the uninterrupted one kept the old bytes. The header takes the block's kind. */
static void* heap_zeroed(vs_main_HeapHeader* block, u_int kind)
{
    *block = (vs_main_HeapHeader){ .blockSz = block->blockSz, .kind = kind };
    __builtin_memset(block + 1, 0, (block->blockSz - 1) * VS_HEAP_UNIT);
    return block + 1;
}

/* The heap grows when a request does not fit (owner decision D1, 2026-12-22). It starts at the original's capacity, so
 * until the original would have run out it hands out the same blocks in the same order; a request the original would
 * have refused extends it past its end instead, by enough for the request rounded up to a step, inside its reservation
 * (psx_types.h ROOD_HEAP_RESERVE). The new space is zeroed (a rewind can leave bytes there from another timeline) and
 * is freed into the list as one block, joining a free block it ends. The blocks always end one unit short of the
 * capacity, as vs_main_initHeap lays them out. A request even the reservation cannot hold fails as before, into the
 * game's own handling, and the host logs it. */
#define HEAP_GROWTH_STEP 0x10000
extern int pc_heap_commit(__SIZE_TYPE__ bytes);                 /* boot_runtime.c */
extern void pc_heap_grown(u_int from, u_int to, u_int request); /* boot_runtime.c: the log line and the count */
extern void pc_heap_exhausted(u_int request);                   /* boot_runtime.c */
static int _growHeap(u_int blockSz)
{
    u_int from = vs_main_heapCapacity;
    unsigned long long want = from + (unsigned long long)blockSz * VS_HEAP_UNIT;
    want = (want + HEAP_GROWTH_STEP - 1) / HEAP_GROWTH_STEP * HEAP_GROWTH_STEP;
    if (want > ROOD_HEAP_RESERVE || !pc_heap_commit((__SIZE_TYPE__)want)) {
        pc_heap_exhausted(blockSz * VS_HEAP_UNIT);
        return 0;
    }
    vs_main_HeapHeader* block = (vs_main_HeapHeader*)ROOD_HEAP_BASE + (from / VS_HEAP_UNIT - 1);
    __builtin_memset(block, 0, (__SIZE_TYPE__)(want - (from / VS_HEAP_UNIT - 1) * VS_HEAP_UNIT));
    block->blockSz = (u_int)(want / VS_HEAP_UNIT) - from / VS_HEAP_UNIT;
    vs_main_heapCapacity = (u_int)want;
    vs_main_freeHeap(block + 1);
    pc_heap_grown(from, vs_main_heapCapacity, blockSz * VS_HEAP_UNIT);
    return 1;
}

static void* heap_alloc_kindR(u_int size, u_int kind)
{
    vs_main_HeapHeader* var_a1;
    vs_main_HeapHeader* var_a2;
    u_int blockSz;

    blockSz = (size + VS_HEAP_UNIT - 1) / VS_HEAP_UNIT + 1;
    var_a2 = &heapA;
    var_a1 = heapA.prev;

    while (1) {
        if (var_a1->blockSz >= blockSz) {
            if (var_a1->blockSz == blockSz) {
                var_a2->prev = var_a1->prev;
                var_a1->prev->next = var_a1->next;
            } else {
                var_a1->blockSz = var_a1->blockSz - blockSz;
                var_a1 += var_a1->blockSz;
                var_a1->blockSz = blockSz;
            }
            return heap_zeroed(var_a1, kind);
        }
        var_a2 = var_a1;
        if (var_a1 == &heapA) {
            return _growHeap(blockSz) ? heap_alloc_kindR(size, kind) : 0;
        }
        var_a1 = var_a1->prev;
    }
}

static void* heap_alloc_kind(u_int size, u_int kind)
{
    u_int blockSz;
    vs_main_HeapHeader* var_a1;
    vs_main_HeapHeader* var_v1;

    var_v1 = &heapA;
    var_a1 = heapA.next;
    blockSz = (size + VS_HEAP_UNIT - 1) / VS_HEAP_UNIT + 1;

    while (1) {
        if (var_a1->blockSz >= blockSz) {
            if (var_a1->blockSz == blockSz) {
                var_v1->next = var_a1->next;
                var_a1->next->prev = var_a1->prev;
            } else {
                vs_main_HeapHeader* temp_v1 = var_a1 + blockSz;
                temp_v1->blockSz = var_a1->blockSz - blockSz;
                temp_v1->kind = VS_HEAP_KIND_none; /* (the rest stays free: its header lies in bytes a block held) */
                temp_v1->prev = var_a1->prev;
                temp_v1->next = var_a1->next;
                temp_v1->prev->next = temp_v1;
                temp_v1->next->prev = temp_v1;
                var_a1->blockSz = blockSz;
            }
            return heap_zeroed(var_a1, kind);
        }
        var_v1 = var_a1;
        if (var_a1 == &heapA) {
            return _growHeap(blockSz) ? heap_alloc_kind(size, kind) : 0;
        }
        var_a1 = var_a1->next;
    }
}

/* With ROOD_HEAP_KIND_SCAN (heap_scan_free's setting), each block's allocation site (the call's return address) is kept
 * by the host (snapshot.c pc_snapshot_heap_block_site), so the census names where a block it lists a word of was made.
 * (game/common/heap.zig's helpers are inlined into their callers: the return address is the site.) */
static void heap_note_site(void* block, void* site)
{
    extern void pc_snapshot_heap_block_site(const void*, const void*) __attribute__((weak));
    if (block && heap_scan_enabled() && pc_snapshot_heap_block_site)
        pc_snapshot_heap_block_site(block, site);
}
__attribute__((noinline)) void* vs_main_allocHeapKindR(u_int size, u_int kind)
{
    void* block = heap_alloc_kindR(size, kind);
    heap_note_site(block, __builtin_extract_return_addr(__builtin_return_address(0)));
    return block;
}
__attribute__((noinline)) void* vs_main_allocHeapKind(u_int size, u_int kind)
{
    void* block = heap_alloc_kind(size, kind);
    heap_note_site(block, __builtin_extract_return_addr(__builtin_return_address(0)));
    return block;
}

/* The kinds' names and what their blocks hold, by id (game_heap_kinds.h). Two entries with one id are two equal case
 * labels: the build stops. */
static const char* const heap_kind_names[] = {
#define HEAP_KIND_NAME(name, id, holds, what) [id] = #name,
    VS_HEAP_KINDS(HEAP_KIND_NAME)
#undef HEAP_KIND_NAME
};
static const unsigned char heap_kind_holds[] = {
#define HEAP_KIND_HOLDS(name, id, holds, what) [id] = VS_HEAP_HOLDS_##holds,
    VS_HEAP_KINDS(HEAP_KIND_HOLDS)
#undef HEAP_KIND_HOLDS
};
static inline void heap_kind_ids_unique(u_int kind)
{
    switch (kind) {
    case VS_HEAP_KIND_none:
#define HEAP_KIND_CASE(name, id, holds, what) case id:
        VS_HEAP_KINDS(HEAP_KIND_CASE)
#undef HEAP_KIND_CASE
        break;
    }
}
const char* vs_main_heapKindName(u_int kind)
{
    if (kind == VS_HEAP_KIND_none)
        return "none";
    return kind < sizeof heap_kind_names / sizeof *heap_kind_names ? heap_kind_names[kind] : NULL;
}
u_int vs_main_heapKindHolds(u_int kind)
{
    return kind < sizeof heap_kind_holds / sizeof *heap_kind_holds ? heap_kind_holds[kind] : 0;
}

/* The heap starts over at the original's capacity: everything in it is given up (the boot, a soft reset, INITBTL's
 * start of play, the ending's credits), so nothing lives past that end, and the original's order of blocks holds
 * again until it would run out (_growHeap). What was made usable stays so (pc_heap_commit). */
void vs_main_initHeap(void)
{
    vs_main_HeapHeader* node = (vs_main_HeapHeader*)ROOD_HEAP_BASE;
    const u_int end = (ROOD_HEAP_ORIGINAL / VS_HEAP_UNIT - 1) * VS_HEAP_UNIT;

    /* Past the blocks' end nothing is state: a heap grown before starts over with its old layout's headers there, so
     * they go (the bytes up to the old capacity; a save holds the heap up to the new one). */
    __builtin_memset((char*)ROOD_HEAP_BASE + end, 0,
        (vs_main_heapCapacity > ROOD_HEAP_ORIGINAL ? vs_main_heapCapacity : ROOD_HEAP_ORIGINAL) - end);
    vs_main_heapCapacity = ROOD_HEAP_ORIGINAL;
    heapA.prev = node;
    heapA.next = node;
    heapA.blockSz = 0;
    node->prev = &heapA;
    node->next = &heapA;
    node->blockSz = vs_main_heapCapacity / VS_HEAP_UNIT - 1;
    node->kind = VS_HEAP_KIND_none; /* (the first header was a block's) */
    heapB.prev = &heapB;
    heapB.next = &heapB;
    heapB.blockSz = 0;
    /* Every place in the old heap is gone: the owners' pointer slots into it are cleared (snapshot.c). */
    extern void pc_snapshot_heap_restarted(void) __attribute__((weak));
    if (pc_snapshot_heap_restarted)
        pc_snapshot_heap_restarted();
}

/* A read of the catalog's file: synchronous (nothing is waited for). */
static int _diskInitRead(int asset, int sector, u_int bytes, void* dest)
{
    extern int pc_asset_read(int asset, int sector, unsigned int size, void* dest); /* asset_catalog.c */
    return pc_asset_read(asset, sector, bytes, dest);
}

/* One of the game's reads asks for a file and the one after it in one go (the original laid them out together): the memory card
 * screen's data and its text. Each is read from its own file. */
static int _companionOf(int asset)
{
    return asset == VS_MCDATA_BIN_ASSET ? VS_MCMAN_BIN_ASSET : -1;
}

static void _readFiles(int asset, int sector, u_int bytes, void* dest)
{
    extern unsigned pc_asset_bytes(int id); /* asset_catalog.c */
    int companion = _companionOf(asset);
    u_int own = (pc_asset_bytes(asset) + 2047) / 2048 * 2048 - (u_int)sector * 2048;

    if (companion < 0 || bytes <= own) {
        _diskInitRead(asset, sector, bytes, dest);
        return;
    }
    _diskInitRead(asset, sector, own, dest);
    _diskInitRead(companion, 0, bytes - own, (char*)dest + own);
}

/* The queue's read of a slot's file. */
static void _readSlot(vs_main_CdQueueSlot const* slot, int index, void* dest)
{
    extern int pc_asset_spans(int asset, int sector, void* data, unsigned size); /* asset_catalog.c */
    pc_queue_trace("R", pc_asset_path(slot->asset), index, slot->size);
    _readFiles(slot->asset, slot->sector, slot->size, dest);
    pc_asset_spans(slot->asset, slot->sector, dest, slot->size); /* a zone's and a room's records of files */
}

/* The main menu's background (MENUBG.BIN), read when the main menu is loaded with it (load_menu_prg.zig). */
void vs_main_loadMenuBackground(void) { _diskInitRead(VS_MENUBG_BIN_ASSET, 0, VS_MENUBG_BIN_SIZE, vs_main_menuBackground); }

/* An overlay's start, by its loader once the load is in: its statics restart (on the PS1 the read of its image did that). */
void vs_main_openOverlay(int asset)
{
    int kind = pc_module_open(asset);
    if (kind == PC_OVERLAY_BATTLE || kind == PC_OVERLAY_SLOT0) {
        pc_battle_overlay_loaded = kind == PC_OVERLAY_BATTLE;
    }
}

/* The ending's music (xa_audio.c plays the stream): started and stopped at the next frame's queue pass, as the game's call asks. */
static void vs_content_updateDiscCommands(void)
{
    switch (vs_main_disk.state) {
    case diskIdle:
    default:
        break;
    case diskReadXaInit:
        pc_xa_attenuation((const unsigned char[4]) { 0x80, 0, 0x80, 0 });
        vs_audio_controlSetDiscVolume(vs_main_disk.xaVolume);
        vs_sound_setCdVol(0x7F);
        pc_xa_stream_start(vs_main_disk.xaAsset);
        vs_main_disk.state = diskStreamXa;
        break;
    case diskStreamXaEnd:
        vs_audio_controlSetDiscVolume(0);
        pc_xa_stream_stop();
        vs_main_disk.state = diskIdle;
        break;
    }
}

int vs_main_diskLoadAsset(int asset, int bytes, void* dest)
{
    return _diskInitRead(asset, 0, bytes, dest);
}

/* Plays a stream asset of the disc (the ending's ENDING.XA) through the CD mixer, `volume` the game's disc volume word. */
int vs_main_streamXa(int asset, int volume)
{
    if (vs_main_disk.state == diskIdle) {
        vs_main_disk.xaAsset = asset;
        vs_main_disk.xaVolume = volume;
        vs_main_disk.state = diskReadXaInit;
        return 1;
    }
    return 0;
}

int vs_main_checkStreamXaEnd(void)
{
    if (vs_main_disk.state == diskStreamXa) {
        vs_main_disk.state = diskStreamXaEnd;
        return 1;
    }
    return 0;
}

static void _diskReset(void) { vs_main_disk.state = diskIdle; }

static void _initCdQueue(void)
{
    int i;

    for (i = 31; i >= 0; --i) {
        _cdQueue[i].state = vs_main_CdQueueStateFree;
    }
}

static vs_main_DiscRead _allocateCdQueueSlot(int asset, int sector, int size)
{
    int i;

    /* A file whose code is linked natively (an overlay module, the effect dispatcher, the screen effect) is opened or simply
     * there; reading its bytes would write them over whatever the loader passed. */
    if (pc_overlay_kind_of(asset) || asset == VS_EFFPURGE_BIN_ASSET || asset == VS_SCREFF2_PRG_ASSET) {
        char line[160];
        pc_format(line, sizeof line, "%s was asked for as a disc read: its code is linked natively", pc_asset_path(asset));
        pc_unimplemented(line);
    }

    for (i = 0; i < 32; ++i) {
        if (_cdQueue[i].state == vs_main_CdQueueStateFree) {
            _cdQueue[i].state = vs_main_CdQueueStateAllocated;
            ++_cdQueue[i].generation;
            _cdQueue[i].asset = asset;
            _cdQueue[i].sector = sector;
            _cdQueue[i].size = size;
            pc_queue_trace("A", pc_asset_path(asset), i, size);
            return (vs_main_DiscRead)_cdQueue[i].generation << 8 | (vs_main_DiscRead)(i + 1);
        }
    }
    pc_unimplemented("the load queue is full: 32 files are waiting or held");
}

/* The slot a handle names while its read lives (allocated and not yet freed), or NULL. */
static vs_main_CdQueueSlot* _liveDiscRead(vs_main_DiscRead read)
{
    unsigned index = (read & 0xFF) - 1;

    if (index >= VS_CD_QUEUE_COUNT || _cdQueue[index].state == vs_main_CdQueueStateFree
        || _cdQueue[index].generation != (unsigned short)(read >> 8)) {
        return NULL;
    }
    return &_cdQueue[index];
}

/* The game's use of a handle that acts on the read (enqueue, dispatch, free, open): one it no longer holds is a fault of the caller,
 * said by name (the original would have acted on whatever read had the slot since). */
static vs_main_CdQueueSlot* _discRead(vs_main_DiscRead read, const char* use)
{
    vs_main_CdQueueSlot* slot = _liveDiscRead(read);

    if (!slot) {
        char line[160];
        pc_format(line, sizeof line, "a disc read was %s after its slot was freed (handle %#x)", use, read);
        pc_unimplemented(line);
    }
    return slot;
}

/* A file the game's tables name: a catalog id (asset_ids.h) and the bytes to read from its start. */
vs_main_DiscRead vs_main_allocateAssetSlot(int asset, int size)
{
    return _allocateCdQueueSlot(asset, 0, size);
}

/* The file that starts `sectors` sectors after file `base`'s first sector: the executable's offset tables (a weapon's, a shape's, a
 * texture's, a sequence's file) count sectors from the first file of their kind. */
int vs_main_assetAfter(int base, int sectors)
{
    int asset = pc_asset_after(base, sectors);

    if (asset < 0) {
        pc_unimplemented("an offset table names a sector that starts no disc file");
    }
    return asset;
}

vs_main_DiscRead vs_main_allocateAssetFileSlot(vs_main_AssetFile const* file)
{
    return vs_main_allocateAssetSlot(file->asset, file->size);
}

/* A file a disc's own data names by sector (a zone's MPD and ZUD tables, the room's background, an actor's sequence): the file and the
 * sector in it the record starts at. This is the one place the game reads such a sector. */
/* An actor's record holds its sequences' first sectors (btSeqLbas, spSeqLbas): a sector of the disc, known only when the actor is
 * set up, turned into its file here, the one sector word the game still holds. */
vs_main_FileSpan vs_main_spanOfSector(u_int sector, int size)
{
    int in_file, asset = sector <= 0x7FFFFFFFu ? pc_asset_at((int)sector, &in_file) : -1;

    if (asset < 0 || asset > 0xFFFF || in_file > 0xFFFF) {
        char line[160];
        pc_format(line, sizeof line, "an actor's sequence names sector %u, which is in no file (or past 65535 sectors into one)", sector);
        pc_unimplemented(line);
    }
    return (vs_main_FileSpan) { (u_short)asset, (u_short)in_file, size };
}

vs_main_DiscRead vs_main_allocateDataSlot(vs_main_FileSpan const* file)
{
    return _allocateCdQueueSlot(file->asset, file->sector, file->size);
}

/* The sound bank's slot is handed to the sound chip's transfer once Loaded; its transfer ends the slot's life. */
int vs_main_cdSlotDispatched(vs_main_DiscRead read)
{
    vs_main_CdQueueSlot const* slot = _liveDiscRead(read);

    return slot && slot->state == vs_main_CdQueueStateDispatched;
}

void vs_main_cdSlotDispatch(vs_main_DiscRead read) { _discRead(read, "dispatched")->state = vs_main_CdQueueStateDispatched; }

void vs_main_freeCdQueueSlot(vs_main_DiscRead read)
{
    vs_main_CdQueueSlot* slot = _discRead(read, "freed");

    pc_queue_trace("F", pc_asset_path(slot->asset), (int)(slot - _cdQueue), 0);
    slot->state = vs_main_CdQueueStateFree;
}

/* A file is read when it is asked for (the host's reads are synchronous), so the game asks nothing more of it before freeing it:
 * the slot stays Allocated, and no Loaded state is kept. The priority enqueue is the same (nothing waits in line). */
void vs_main_cdEnqueue(vs_main_DiscRead read, void* dest)
{
    vs_main_CdQueueSlot* slot = _discRead(read, "enqueued");
    int index = (int)(slot - _cdQueue);

    pc_queue_trace("E", pc_asset_path(slot->asset), index, 0);
    _readSlot(slot, index, dest);
}

void vs_main_cdEnqueuePriority(vs_main_DiscRead read, void* dest) { vs_main_cdEnqueue(read, dest); }

static void _nop4(void) { }

static void _processCdQueue(void) { vs_content_updateDiscCommands(); }

int vs_audio_musicBeatPosition(void) { return vs_Sound_GetMusicPosition(); }

void vs_audio_saveMusicPlaybackState(void) { vs_audio_playbackSaveMusicState(); }

void vs_audio_setMusicJumpThreshold(int arg0)
{
#ifndef ROOD_PC_NO_AUDIO
    vs_audio_controlSetMusicBranchThreshold((void*)(__UINTPTR_TYPE__)(u_int)arg0);
#endif
}

int vs_audio_stopMusicSlotPlayback(int id)
{
    u_int new_var;
    int var_a1;

    if (id != 0) {
        if (vs_main_soundData.musicHandleBySlot[id - 1] != 0xFFFF) {
            vs_audio_playbackStopMusic(vs_main_soundData.musicHandleBySlot[id - 1]);
            vs_main_soundData.musicHandleBySlot[id - 1] = 0xFFFF;
        }
        if (vs_main_soundData.currentMusicSlot == id) {
            vs_main_soundData.currentMusicSlot = 0;
            vs_main_soundData.currentMusicData = NULL;
            vs_main_soundData.currentMusicHandle = 0xFFFF;
        }
        return 1;
    }
    vs_audio_controlStopAllMusic();
    vs_main_soundData.currentMusicSlot = 0;
    vs_main_soundData.currentMusicData = NULL;
    vs_main_soundData.currentMusicHandle = 0xFFFF;

    new_var = 0xFFFF;
    for (var_a1 = 3; var_a1 >= 0; --var_a1) {
        vs_main_soundData.musicHandleBySlot[var_a1] = new_var;
    }
    return 1;
}

int vs_main_queueMusicSlot(int id)
{
#ifdef ROOD_PC_NO_AUDIO
    extern void pc_log(const char*);
    pc_log("music restart skipped: diagnostic audio backend is disabled");
    return 0;
#endif

    u_int temp_v0;

    if (id != 0) {
        if (vs_main_soundData.musicData[id - 1] != 0) {
            vs_main_soundData.currentMusicSlot = id;
            vs_main_soundData.currentMusicData = vs_main_soundData.musicData[id - 1];
            temp_v0 = vs_audio_playbackQueueMusicTransition(vs_main_soundData.currentMusicData);
            if (temp_v0 != 0) {
                vs_main_soundData.musicHandleBySlot[id - 1] = temp_v0;
                vs_main_soundData.currentMusicHandle = temp_v0;
            }
            vs_main_soundData.currentMusicId = vs_main_soundData.musicIds[id - 1];
        }
        return vs_main_soundData.currentMusicHandle;
    }
    return 0;
}

int vs_audio_crossfadeMusicSlot(int id, int arg1, u_int arg2)
{
    u_int temp_v0;

    if (id != 0) {
        if (vs_main_soundData.musicData[id - 1] != 0) {
            vs_main_soundData.currentMusicSlot = id;
            vs_main_soundData.currentMusicData = vs_main_soundData.musicData[id - 1];
            temp_v0 =
                vs_audio_playbackCrossfadeMusic(vs_main_soundData.currentMusicData, arg2, arg1);
            if (temp_v0 != 0) {
                vs_main_soundData.musicHandleBySlot[id - 1] = temp_v0;
                vs_main_soundData.currentMusicHandle = temp_v0;
            }
            vs_main_soundData.currentMusicId = vs_main_soundData.musicIds[id - 1];
        }
        return vs_main_soundData.currentMusicHandle;
    }
    return 0;
}

int vs_audio_playMusicSlot(int id, int arg1, int arg2)
{
#ifdef ROOD_PC_NO_AUDIO
    extern void pc_log(const char*);
    pc_log("music start skipped: diagnostic audio backend is disabled");
    return 0;
#endif

    u_int temp_v0;

    if (id != 0) {
        if (vs_main_soundData.musicData[id - 1] != 0) {
            vs_main_soundData.currentMusicSlot = id;
            vs_main_soundData.currentMusicData = vs_main_soundData.musicData[id - 1];
            vs_audio_controlFadeMusicVolume(0, arg2, arg1);
            temp_v0 = vs_audio_playbackStartMusic(vs_main_soundData.currentMusicData);
            if (temp_v0 != 0) {
                vs_main_soundData.musicHandleBySlot[id - 1] = temp_v0;
                vs_main_soundData.currentMusicHandle = temp_v0;
                vs_audio_controlFadeMusicVolume(0, arg2, arg1);
            }
            vs_main_soundData.currentMusicId = vs_main_soundData.musicIds[id - 1];
        }
        return vs_main_soundData.currentMusicHandle;
    }
    return 0;
}

#ifdef ROOD_PC
/* Overlays call this by address; keep an out-of-line copy for the host build
 * (build_boot.py globalizes it). */
__attribute__((used, noinline))
#endif
static int vs_main_getcurrentMusicSlot(void)
{
    return vs_main_soundData.currentMusicSlot;
}

int vs_main_getCurrentMusicId(void)
{
    if (vs_main_soundData.currentMusicSlot != 0) {
        return vs_main_soundData.musicIds[vs_main_soundData.currentMusicSlot - 1];
    }
    return 0;
}

int vs_main_loadMusicSlot(int id, int targetSlot)
{
    int size;

    if (id > 0 && targetSlot > 0) {
        int slot = targetSlot - 1;

        if (targetSlot < 5) {
            if (vs_main_soundData.musicIds[slot] != id) {
                do {
                    if (vs_main_soundData.musicData[slot] != 0) {
                        vs_main_nop10(142, 0);
                        vs_main_freeMusic(targetSlot);
                    }
                } while (0);

                size = _musicFileSizes[id];

                if ((vs_main_soundData.musicQueueSlot[slot] != 0)
                    && (vs_main_soundData.musicQueueSlot[slot]
                        != (vs_main_DiscRead)-1)) {
                    vs_main_nop9(0x98, 0);
                }

                vs_main_soundData.musicQueueSlot[slot] = vs_main_allocateAssetSlot(_musicAssets[id], size);

                if (vs_main_soundData.musicData[slot] != 0) {
                    vs_main_nop9(0x8E, 0);
                }
                vs_main_soundData.musicData[slot] = VS_HEAP_BYTES_R(music_file, size);
                vs_main_cdEnqueue(vs_main_soundData.musicQueueSlot[slot],
                    vs_main_soundData.musicData[slot]);
                vs_main_soundData.musicIds[slot] = id;
            }
            return targetSlot;
        }
    }
    vs_main_nop9(0x8E, 0);
    return 0;
}

/* Frees a music file's read. It returned 1 while the read was not yet in, for the caller to wait: a read is in when it is queued. */
void vs_main_clearMusicLoadSlot(u_int slot)
{
    if ((slot - 1) < 4 && vs_main_soundData.musicQueueSlot[slot - 1] != VS_DISC_READ_NONE) {
        vs_main_freeCdQueueSlot(vs_main_soundData.musicQueueSlot[slot - 1]);
        vs_main_soundData.musicQueueSlot[slot - 1] = VS_DISC_READ_NONE;
    }
}

void vs_main_clearMusicLoadQueue(void)
{
    u_int i;

    for (i = 1; i <= 4; ++i) {
        vs_main_clearMusicLoadSlot(i);
    }
}

int vs_main_freeMusic(int slotId)
{
    vs_audio_stopMusicSlotPlayback(slotId);

    if (vs_main_soundData.musicData[slotId - 1] == 0) {
        return 0;
    }

    vs_main_freeHeapR(vs_main_soundData.musicData[slotId - 1]);
    vs_main_soundData.musicData[slotId - 1] = 0;
    vs_main_soundData.musicIds[slotId - 1] = 0;
    return 1;
}

static int nop5(void) { return 0; }

int vs_audio_musicSlotVolume(int arg0)
{
    if (arg0 != 0) {
        if (vs_main_soundData.musicHandleBySlot[arg0 - 1] != 0xFFFF) {
            return vs_audio_playbackMusicVolume(vs_main_soundData.musicHandleBySlot[arg0 - 1]);
        }
    }
    return 0;
}

int vs_audio_queryMusicSlotVolume(int arg0) { return vs_audio_musicSlotVolume(arg0); }

int vs_audio_fadeMusicSlotVolume(int id, int arg1, int arg2)
{
    if (vs_main_soundData.currentMusicSlot == id) {
#ifndef ROOD_PC_NO_AUDIO
        vs_audio_controlFadeMusicVolume(vs_main_soundData.currentMusicHandle, arg2, arg1);
#endif
        return 1;
    }
    return 0;
}

int vs_audio_fadeMusicSlotTempo(int id, int arg1, int arg2)
{
    if (vs_main_soundData.currentMusicSlot == id) {
        vs_audio_controlFadeMusicTempoScale(arg2, arg1);
        return 1;
    }
    return 0;
}

int vs_audio_fadeMusicSlotPitch(int id, int arg1, int arg2)
{
    if (vs_main_soundData.currentMusicSlot == id) {
        vs_audio_controlFadeMusicPitchScale(arg2, arg1);
        return 1;
    }
    return 0;
}

static int nop6(void) { return 0; }

static int nop7(void) { return 0; }

void vs_main_stopMusic(void)
{
    int id = vs_main_soundData.currentMusicSlot;
    if (id != 0) {
        vs_audio_stopMusicSlotPlayback(id);
        vs_main_freeMusic(id);
    }
}

static void vs_audio_playSfxOnPrimaryChannel(int arg0)
{
    vs_audio_playbackPlaySoundEffect(arg0 & 0xFFFF, vs_audio_nextSfxChannelGroup1, 0x80, 0x7F);

    if (!((vs_audio_nextSfxChannelGroup1 *= 2) & 1)) {
        vs_audio_nextSfxChannelGroup1 = 1;
    }
}

static void vs_audio_playBuiltInSfxChannel(int id, int arg1, int arg2, int arg3)
{
    if (arg1 == 0x200) {
        if (id != vs_audio_playbackSoundEffectIdForTag(0x200)) {
            vs_audio_playbackPlaySoundEffect(id, 0x200, arg2, arg3);
        }
    } else {
        vs_audio_playbackPlaySoundEffect(id, arg1, arg2, arg3);
    }
}

static void vs_audio_playSfxProgramChannel(void* data, int arg1, int arg2, int arg3)
{
    if (arg1 == 0x200) {
        if ((__UINTPTR_TYPE__)data != vs_audio_playbackSoundEffectIdForTag(0x200)) {
            vs_audio_playbackPlaySoundEffectBlob(data, 0x200, arg2, arg3);
        }
    } else {
        vs_audio_playbackPlaySoundEffectBlob(data, arg1, arg2, arg3);
    }
}

void vs_main_playSfx(int arg0, long id, int arg2, int arg3)
{
#ifdef ROOD_PC_NO_AUDIO
    return;
#endif

    void* var_s0_2;

    switch (arg0) {
    case 0x7E:
    case 0xFE:
        if (vs_audio_isBuiltInSfx((void*)(id & 0xFFFF)) != 0) {
            vs_audio_playBuiltInSfxChannel(id & 0xFFFF, vs_audio_nextSfxChannelGroup7E, arg2, arg3);
            vs_audio_nextSfxChannelGroup7E *= 2;
            if (!(vs_audio_nextSfxChannelGroup7E & 0x7E)) {
                vs_audio_nextSfxChannelGroup7E = 2;
            }
        } else {
            vs_audio_playBuiltInSfxChannel(id & 0xFFFF, 0, arg2, arg3);
        }
        break;

    case 0x100:
    case 0x200:
        if (vs_audio_isBuiltInSfx((void*)(id & 0xFFFF)) != 0) {
            vs_audio_playBuiltInSfxChannel(id & 0xFFFF, vs_audio_nextSfxChannelGroup200, arg2, arg3);
        } else {
            vs_audio_playBuiltInSfxChannel(id & 0xFFFF, 0, arg2, arg3);
        }
        break;

    case 0xFF000:
#ifdef ROOD_PC
        /* No sound effect set current (none loaded, or freed): the PS1 read
         * whatever sfxData[-1] or a NULL set held; a scene started out of
         * its story's order (the cutscene viewer) can get here. Silent. */
        if (vs_main_soundData.currentSfxId < 1 || vs_main_soundData.currentSfxId > 3
            || vs_main_soundData.sfxData[vs_main_soundData.currentSfxId - 1]
                   == NULL) {
            break;
        }
#endif
        var_s0_2 = vs_main_soundData.sfxData[vs_main_soundData.currentSfxId - 1];
        var_s0_2 += *((int*)var_s0_2 + id + 1);
        if (vs_audio_isBuiltInSfx(var_s0_2) != 0) {
            vs_audio_playSfxProgramChannel(var_s0_2, vs_audio_nextSfxChannelGroupFF000, arg2, arg3);
            vs_audio_nextSfxChannelGroupFF000 *= 2;
            if (!(vs_audio_nextSfxChannelGroupFF000 & arg0)) {
                vs_audio_nextSfxChannelGroupFF000 = 0x1000;
            }
        } else {
            vs_audio_playSfxProgramChannel(var_s0_2, 0, arg2, arg3);
        }
        break;

    case 0xF00000:
        var_s0_2 = vs_main_soundData.sfxData[2];
        var_s0_2 += *((int*)var_s0_2 + id + 1);
        if (vs_audio_isBuiltInSfx(var_s0_2) != 0) {
            vs_audio_playSfxProgramChannel(var_s0_2, vs_audio_nextSfxChannelGroupF00000, arg2, arg3);
            vs_audio_nextSfxChannelGroupF00000 *= 2;
            if (!(vs_audio_nextSfxChannelGroupF00000 & arg0)) {
                vs_audio_nextSfxChannelGroupF00000 = 0x100000;
            }
        } else {
            vs_audio_playSfxProgramChannel(var_s0_2, 0, arg2, arg3);
        }
        break;

    default:
        vs_main_nop10(0x95, 0);
        break;
    }
}

void vs_main_playSfxDefault(int arg0, int id)
{
#ifdef ROOD_PC
    /* dev_rpc.c: counted for the smokes (RPC sfx) */
    extern void pc_sfx_played(int bank, int id);
    pc_sfx_played(arg0, id);
#endif
    vs_main_playSfx(arg0, id, 0x80, 0x7F);
}

#ifdef ROOD_PC
/* The file screens' beat between the select sound and the file's own sound (MENU7 260.c, TITLE 22C.c: load, save).
 * On the PS1 the card's access time stood between the select sound (a file chosen) and the done sound (loaded, saved);
 * the JSON saves finish in a frame, so the two ran together. The file step (_loadSaveData, _saveFile) now waits, once
 * it starts, while the select sound still runs on its effect channel (25AC.c pc_sfx_id_running) and then
 * file_cue_extra_ms more, file_cue_max_ms at most in all. Settings (project_settings.cpp: the settings RPC, the
 * developer overlay's Saves panel; defined there, 100 and 2000). Times count vsyncs at 60 Hz. */
extern int pc_file_cue_extra_ms, pc_file_cue_max_ms;
/* The last wait (RPC sfx file_cue): the vsync it began, the vsync the select sound was last seen running (the begin
 * when it had already ended), the vsync the file step went on, and the waits so far. */
unsigned pc_file_cue_report[4];
extern unsigned pc_vsync_count(void);
extern int pc_sfx_id_running(u_int id);

void pc_file_cue_begin(unsigned state[3])
{
    state[0] = state[1] = pc_vsync_count();
    state[2] = 1;
    pc_file_cue_report[0] = pc_file_cue_report[1] = state[0];
    pc_file_cue_report[2] = 0;
}

int pc_file_cue_hold(unsigned state[3])
{
    unsigned now = pc_vsync_count();
    if (!state[2])
        return 0;
    if (pc_sfx_id_running(5)) /* VS_SFX_MENUSELECT */
        state[1] = now;
    pc_file_cue_report[1] = state[1];
    int extra = pc_file_cue_extra_ms < 0 ? 0 : pc_file_cue_extra_ms;
    int most = pc_file_cue_max_ms < 0 ? 0 : pc_file_cue_max_ms;
    if ((now - state[1]) * 1000u < (unsigned)extra * 60u && (now - state[0]) * 1000u < (unsigned)most * 60u)
        return 1;
    state[2] = 0;
    pc_file_cue_report[2] = now;
    ++pc_file_cue_report[3];
    return 0;
}
#endif

int vs_main_computeSfxPan(int coords, int z)
{
    int v0;
    int new_var2;
    int v1;

    v0 = coords;

    if (coords < 0) {
        v0 += 0xFFFF;
    }

    v0 = (v0 >> 16) << 16;
    coords = (short)(coords - v0) - 160;
    coords = (coords * 3) / 10;

    if (coords < -96) {
        coords = -96;
    }

    if (coords > 96) {
        coords = 96;
    }

    coords += 128;
    v1 = z - 768;

    if (v1 < 0) {
        v1 = 0;
    }

    if (v1 > 4095) {
        v1 = 4095;
    }

    v0 = v1;

    if (v1 < 0) {
        v0 = v1 + 31;
    }

    v0 >>= 5;
    v1 = 127;

    new_var2 = v1 - v0;
    return (coords << 16) + new_var2;
}

extern const void* pc_camera_stick_drawn_view(void) __attribute__((weak)); /* camera_stick.h */
extern int pc_gte_anchored;                                                /* widescreen.h */
extern void pc_sound_placed(int slot, const SVECTOR* at, int heard);       /* dev_rpc.c: RPC sfx "placed" */
/* Where a sound in the world is heard from: its place in the view the player sees. While the actors are posed, vs_view holds the game's own
 * view (battle_exec.zig); during an action another one is drawn (camera_stick.c: the stick's turn, the action camera's framing, the eye
 * view), and a sound panned by the game's came from the other side of the picture. A wide picture pans as the 4:3 one: by the
 * projection at its own width. */
vs_gte_result pc_sound_seen(SVECTOR* at)
{
    const MATRIX* drawn = pc_camera_stick_drawn_view ? pc_camera_stick_drawn_view() : NULL;
    vs_gte_view view = vs_gte_view_of(drawn ? drawn : &vs_view.viewMatrix, vs_gte_screen_current());
    pc_gte_anchored++;
    vs_gte_result seen = vs_gte_project(&view, at);
    pc_gte_anchored--;
    return seen;
}

static void _do_panSfx(int arg0, int arg1, int coords, int z)
{
    coords = vs_main_computeSfxPan(coords, z);
    z = coords & 0xFFFF;
    coords = coords >> 0x10;
    if (z > 0) {
        vs_main_playSfx(arg0, arg1, coords, z);
    }
}

void vs_main_panSfx(int arg0, int arg1, SVECTOR* vec)
{
    vs_gte_result projected = pc_sound_seen(vec);

    pc_sound_placed(-1, vec, vs_main_computeSfxPan(projected.sxy, projected.otz));
    _do_panSfx(arg0, arg1, projected.sxy, projected.otz);
}

static __UINTPTR_TYPE__ vs_audio_resolveSfxProgram(int arg0, int arg1)
{
    __UINTPTR_TYPE__ temp_v1;

    switch (arg0) {
    case 0x1:
    case 0x7E:
    case 0xFE:
    case 0x100:
    case 0x200:
        temp_v1 = 0;
        break;
    case 0xFF000:
    case 0xF00000:
#ifdef ROOD_PC
        /* No set current: as in vs_main_playSfx (the cutscene viewer). */
        if (vs_main_soundData.currentSfxId < 1 || vs_main_soundData.currentSfxId > 3
            || vs_main_soundData.sfxData[vs_main_soundData.currentSfxId - 1]
                   == NULL) {
            temp_v1 = 0;
            break;
        }
#endif
        temp_v1 = (__UINTPTR_TYPE__)vs_main_soundData.sfxData[vs_main_soundData.currentSfxId - 1];
        temp_v1 = temp_v1 + (arg1 + (int*)temp_v1)[1];
        break;
    default:
        vs_main_nop10(0x95, 0);
        temp_v1 = 0;
        break;
    }
    return temp_v1;
}

void vs_audio_fadeSfxVolume(int arg0, int arg1, int arg2, char arg3)
{
#ifdef ROOD_PC_NO_AUDIO
    /* Sound-effect volume/pan command; no sequencer runs in this diagnostic. */
    return;
#endif

    __UINTPTR_TYPE__ temp_v0;

    if (arg1 != 0) {
        temp_v0 = vs_audio_resolveSfxProgram(arg0, arg1);

        if (temp_v0 != 0) {
            vs_audio_controlFadeSoundEffectVolume(temp_v0, 0, arg3, arg2);
        } else {
            do {
                vs_audio_controlFadeSoundEffectVolume(arg1, 0, arg3, arg2);
            } while (0);
        }
    } else {
        vs_audio_controlFadeSoundEffectVolume(0, arg0, arg3, arg2);
    }
}

void vs_audio_fadeSfxPitch(int arg0, int arg1, int arg2, char arg3)
{
#ifdef ROOD_PC_NO_AUDIO
    /* Sound-parameter command; the diagnostic has no active sequencer. */
    return;
#endif

    __UINTPTR_TYPE__ temp_v0;

    if (arg1 != 0) {
        temp_v0 = vs_audio_resolveSfxProgram(arg0, arg1);
        if (temp_v0 != 0) {
            vs_audio_controlFadeSoundEffectPitch(temp_v0, 0, arg3, arg2);
        } else {
            do {
                vs_audio_controlFadeSoundEffectPitch(arg1, 0, arg3, arg2);
            } while (0);
        }
    } else {
        vs_audio_controlFadeSoundEffectPitch(0, arg0, arg3, arg2);
    }
}

void vs_audio_fadeSfxPan(int arg0, int arg1, int arg2, char arg3)
{
#ifdef ROOD_PC_NO_AUDIO
    /* Sound-parameter command; the diagnostic has no active sequencer. */
    return;
#endif

    if (arg1 != 0) {
        __UINTPTR_TYPE__ program = vs_audio_resolveSfxProgram(arg0, arg1);
        if (program != 0) {
            vs_audio_controlFadeSoundEffectPan(program, 0, arg3, arg2);
        } else {
            do {
                vs_audio_controlFadeSoundEffectPan(arg1, 0, arg3, arg2);
            } while (0);
        }
    } else {
        vs_audio_controlFadeSoundEffectPan(0, arg0, arg3, arg2);
    }
}

void vs_audio_stopSfx(int arg0, int arg1)
{
#ifdef ROOD_PC_NO_AUDIO
    /* Stop-sound command; the diagnostic does not start a sound sequencer. */
    return;
#endif

    if (arg1 != 0) {
        __UINTPTR_TYPE__ program = vs_audio_resolveSfxProgram(arg0, arg1);

        if (program != 0) {
            vs_audio_playbackStopSoundEffects(program, 0);
        } else {
            vs_audio_playbackStopSoundEffects(arg1, 0);
        }
    } else {
        vs_audio_playbackStopSoundEffects(0, arg0);
    }
}

void vs_audio_stopAllSfxPlayback(void)
{
#ifndef ROOD_PC_NO_AUDIO
    vs_audio_controlStopSceneSoundEffects();
#endif
}

int vs_main_loadSfxSlot(int id, u_int slot)
{
    int size;

    if (slot - 1 < 3) {
        if (vs_main_soundData.sfxData[slot - 1] == NULL) {
            u_int index = slot - 1;
            size = _seFileSizes[id];

            if ((vs_main_soundData.sfxQueueSlot[index] != VS_DISC_READ_NONE)
                && (vs_main_soundData.sfxQueueSlot[index]
                    != (vs_main_DiscRead)-1)) {
                vs_main_nop9(0x8F, 0);
            }

            vs_main_soundData.sfxQueueSlot[index] = vs_main_allocateAssetSlot(_seAssets[id], size);

            if (vs_main_soundData.sfxData[index] != NULL) {
                vs_main_nop9(0x90, 0);
            }

            vs_main_soundData.sfxIds[index] = id;
            vs_main_soundData.sfxData[index] = VS_HEAP_BYTES_R(sfx_file, size);
            vs_main_cdEnqueue(vs_main_soundData.sfxQueueSlot[index],
                vs_main_soundData.sfxData[index]);

            return slot;
        }
    }
    return 0;
}

/* Frees a sound set's read (as vs_main_clearMusicLoadSlot: no wait is left). */
void vs_main_freeSfxQueueSlot(u_int slot)
{
    if ((slot - 1) < 3 && vs_main_soundData.sfxQueueSlot[slot - 1] != VS_DISC_READ_NONE) {
        vs_main_freeCdQueueSlot(vs_main_soundData.sfxQueueSlot[slot - 1]);
        vs_main_soundData.sfxQueueSlot[slot - 1] = VS_DISC_READ_NONE;
    }
}

int vs_main_setCurrentSfx(int id)
{
    if ((id - 1u < 3) && vs_main_soundData.sfxData[id - 1] != NULL) {
        vs_main_soundData.currentSfxId = id;
        return 1;
    }
    return 0;
}

int vs_main_freeSfx(u_int id)
{
    if ((id - 1) < 3) {
        if (vs_main_soundData.sfxData[id - 1] != NULL) {
            if (vs_main_soundData.currentSfxId == id) {
                vs_main_soundData.currentSfxId = 0;
            }
#ifndef ROOD_PC_NO_AUDIO
            vs_audio_playbackStopSoundEffects(-2, 0);
            vs_audio_playbackStopSoundEffects(0, 0xFF000);
#endif
            vs_main_freeHeapR(vs_main_soundData.sfxData[id - 1]);
            vs_main_soundData.sfxIds[id - 1] = 0;
            vs_main_soundData.sfxData[id - 1] = 0;
            return 1;
        }
    }
    return 0;
}

int vs_audio_bindRoomSfxBank(void* arg0)
{
    /* the PS1 reached sfxData[2] as unk14[16] */
    if (vs_main_soundData.sfxData[2] == 0) {
        vs_main_soundData.sfxData[2] = arg0;
        return 1;
    }
    return 0;
}

int vs_audio_unbindRoomSfxBank(void)
{
#ifndef ROOD_PC_NO_AUDIO
    vs_audio_playbackStopSoundEffects(-2, 0);
    vs_audio_playbackStopSoundEffects(0, 0xF00000);
#endif
    vs_main_soundData.sfxData[2] = NULL;
    return 1;
}

void vs_audio_playBankSfx(int arg0, u_int arg1[], u_int arg2, int arg3, int arg4)
{
    int var_s0;
    void* temp_s1;

    temp_s1 = arg1;

    if (arg2 < arg1[0]) {
        temp_s1 = (char*)arg1 + (arg1 + arg2)[1];
        var_s0 = 0;

        if (arg0 == 0x180) {
            var_s0 = vs_audio_nextSfxChannelGroup180;
            vs_audio_nextSfxChannelGroup180 *= 2;
            if (!(vs_audio_nextSfxChannelGroup180 & 0x180)) {
                vs_audio_nextSfxChannelGroup180 = 0x80;
            }
        } else if (arg0 == 0x200) {
            var_s0 = vs_audio_nextSfxChannelGroup200;
            vs_audio_nextSfxChannelGroup200 *= 2;
            if (!(vs_audio_nextSfxChannelGroup200 & 0x200)) {
                vs_audio_nextSfxChannelGroup200 = arg0;
            }
        } else if (arg0 == 0xF00000) {
            var_s0 = vs_audio_nextSfxChannelGroupF00000;
            vs_audio_nextSfxChannelGroupF00000 *= 2;
            if (!(vs_audio_nextSfxChannelGroupF00000 & arg0)) {
                vs_audio_nextSfxChannelGroupF00000 = 0x100000;
            }
        } else if (arg0 == 0x7E) {
        } else {
            vs_main_nop10(0x95, 0);
        }
#ifndef ROOD_PC_NO_AUDIO
        vs_audio_playSfxProgramChannel(temp_s1, var_s0, arg3, arg4);
#endif
    }
}

void vs_audio_playBankSfxCentered(int arg0, int* arg1, u_int arg2)
{
    vs_audio_playBankSfx(arg0, arg1, arg2, 0x80, 0x7F);
}

static void vs_audio_playProjectedBankSfx(int arg0, u_int arg1[], int arg2, int arg3, int arg4)
{
    int temp_t0;
    int var_v0;
    int var_v1;

    var_v1 = arg3;
    var_v0 = arg3;
    arg3 = var_v0 >> 0x10;

    if (var_v1 < 0) {
        var_v0 = var_v1 + 0xFFFF;
    }

    arg3 = var_v0 >> 0x10;
    var_v0 = arg3 << 0x10;
    arg3 = var_v1 - var_v0;

    if (arg3 < 0) {
        arg3 = 0;
    }

    if (arg3 >= 0x141) {
        arg3 = 0x140;
    }

    var_v0 = arg3 + ((u_int)arg3 >> 0x1F);
    var_v0 >>= 1;
    arg3 = var_v0 + 0x30;
    temp_t0 = arg4;

    if (temp_t0 < 0) {
        temp_t0 = 0;
    }

    if (temp_t0 >= 0x401) {
        temp_t0 = 0x400;
    }

    var_v1 = temp_t0;

    if (temp_t0 < 0) {
        var_v1 += 7;
    }

    temp_t0 = 0x7F - (var_v1 >> 3);

    if (temp_t0 > 0) {
        vs_audio_playBankSfx(arg0, arg1, arg2, arg3, temp_t0);
    }
}

static void vs_audio_playWorldBankSfx(int arg0, u_int* arg1, int arg2, SVECTOR* vec)
{
    vs_gte_view view = vs_gte_view_of(&vs_view.viewMatrix, vs_gte_screen_current());
    vs_gte_result projected = vs_gte_project(&view, vec);

    vs_audio_playProjectedBankSfx(arg0, arg1, arg2, projected.sxy, projected.otz);
}

void vs_audio_stopBankSfx(int arg0, int* arg1, int arg2)
{
#ifdef ROOD_PC_NO_AUDIO
    /* Positional stop-sound command; no sequencer is active in this diagnostic. */
    return;
#endif

    int var_a1;
    __UINTPTR_TYPE__ var_a0 = (__UINTPTR_TYPE__)((char*)arg1 + (arg1 + arg2)[1]);

    if (arg2 != 0) {
        var_a1 = 0;
    } else {
        var_a0 = 0;
        var_a1 = arg0;
    }
    vs_audio_playbackStopSoundEffects(var_a0, var_a1);
}

void vs_audio_fadeBankSfxVolume(int arg0, int* arg1, int arg2, int arg3, int arg4)
{
    __UINTPTR_TYPE__ a0 = (__UINTPTR_TYPE__)((char*)arg1 + (arg2 + arg1)[1]);

    if (arg2 == 0) {
        vs_audio_controlFadeSoundEffectVolume(0, arg0, arg4 & 0xFF, arg3);
    } else {
        vs_audio_controlFadeSoundEffectVolume(a0, 0, arg4 & 0xFF, arg3);
    }
}

static void vs_audio_stopCutsceneStream(void) { vs_audio_controlStopCutsceneStream(); }

static int vs_audio_playCutsceneStreamSlot(int arg0, int arg1, int arg2)
{
    if ((arg0 - 1u) < 3) {
        if (vs_main_soundData.sfxStreamData[arg0 - 1] != 0) {
            vs_audio_controlFadeCutsceneVolume(0, arg2);
            vs_audio_controlStartCutsceneStream(vs_main_soundData.sfxStreamData[arg0 - 1], arg1, 1);
            return 1;
        }
    }
    return 0;
}

static void vs_audio_playCutsceneStreamSlotCentered(int arg0) { vs_audio_playCutsceneStreamSlot(arg0, 0x80, 0x7F); }

static int vs_audio_freeCutsceneStreamSlot(int arg0)
{
    if ((arg0 - 1u) < 3) {
        if (vs_main_soundData.sfxStreamData[arg0 - 1] != 0) {
            vs_audio_controlStopCutsceneStream();
            vs_main_freeHeapR(vs_main_soundData.sfxStreamData[arg0 - 1]);
            vs_main_soundData.sfxStreamData[arg0 - 1] = 0;
            return 1;
        }
    }
    return 0;
}

int vs_audio_bindRoomCutsceneStream(void* arg0)
{
    /* the PS1 reached sfxStreamData[2] through the music handle array at index 22 */
    if (vs_main_soundData.sfxStreamData[2] == 0) {
        vs_main_soundData.sfxStreamData[2] = arg0;
        return 3;
    }
    return 0;
}

int vs_audio_unbindRoomCutsceneStream(void)
{

    if (vs_main_soundData.sfxStreamData[2] != 0) {
        vs_audio_controlStopCutsceneStream();
        vs_main_soundData.sfxStreamData[2] = 0;
        return 1;
    }
    return 0;
}

static void _loadSoundFile(int file)
{
#ifdef ROOD_PC_NO_AUDIO
    extern void pc_log(const char*);
    pc_log("sound-bank load skipped: diagnostic audio backend is disabled");
    return;
#endif

    int size;
    int new_var;
    int temp_v1;
    int var_a0;

    temp_v1 = vs_audio_playbackPackedMusicSampleBankIds();
    var_a0 = temp_v1 >> 0x10;
    new_var = temp_v1;

    if (temp_v1 < 0) {
        var_a0 = (temp_v1 + 0xFFFF) >> 0x10;
    }
    if (((new_var - (var_a0 << 0x10)) == file) || (var_a0 == file)) {
        return;
    }
    size = _soundFileSizes[file];

    if (vs_main_soundData.soundQueueSlot) {
        if (vs_main_soundData.soundQueueSlot != (vs_main_DiscRead)-1) {
            vs_main_nop9(0x93 & 0xFFu, 0);
        }
    }
    vs_main_soundData.soundQueueSlot = vs_main_allocateAssetSlot(_soundAssets[file], size);
    if (vs_main_soundData.soundData != 0) {
        vs_main_nop9(0x94, 0);
    }
    new_var = 1;
    vs_main_soundData.soundData = VS_HEAP_BYTES_R(sound_file, size);
    vs_main_soundData.soundFileId = file;
    vs_main_cdEnqueue(
        vs_main_soundData.soundQueueSlot, vs_main_soundData.soundData);
}

void vs_main_loadSoundFile(int id) { _loadSoundFile(_soundFileMap[id]); }

int vs_main_processSoundQueue(void)
{
    int temp_v0;

    if (vs_main_soundData.soundQueueSlot != VS_DISC_READ_NONE) {
        if (vs_main_cdSlotDispatched(vs_main_soundData.soundQueueSlot)) {
            temp_v0 = vs_sound_spuTransferring();
            if (temp_v0 == 0) {
                vs_main_freeCdQueueSlot(vs_main_soundData.soundQueueSlot);
                vs_main_soundData.soundQueueSlot = VS_DISC_READ_NONE;
                vs_main_freeHeapR(vs_main_soundData.soundData);
                vs_main_soundData.soundData = NULL;
                vs_main_soundData.soundFileId = 0;
                return 0;
            }
            if (temp_v0 == -1) {
                vs_main_freeCdQueueSlot(vs_main_soundData.soundQueueSlot);
                vs_main_soundData.soundQueueSlot = VS_DISC_READ_NONE;
                vs_main_freeHeapR(vs_main_soundData.soundData);
                vs_main_soundData.soundData = NULL;
                vs_main_soundData.soundFileId = 0;
                return -1;
            }
            return 1;
        }
        /* (not yet handed to the sound chip: the file is in, a read is in when it is queued) */
        vs_main_cdSlotDispatch(vs_main_soundData.soundQueueSlot);
        vs_audio_samplesLoadMusicBank(vs_main_soundData.soundData, 0);
        return 1;
    }
    return 0;
}

void vs_main_setMonoSound(int set) { vs_sound_setMonoSound(set); }

static void vs_audio_setXaVolumeMaximum(void) { vs_audio_controlSetDiscVolume(0x7FFF); }

static void _loadMenuSound(void)
{
#ifdef ROOD_PC_NO_AUDIO
    extern void pc_log(const char*);
    pc_log("audio disabled for boot diagnostic; skipping SPU initialization");
    vs_main_resetSound();
    return;
#endif

    void* buf;

    InitSound();
    vs_sound_setCdVol(0x7F);
    buf = VS_HEAP_BYTES_R(wave_file, VS_WAVE0000_DAT_SIZE);
    vs_main_diskLoadAsset(VS_WAVE0000_DAT_ASSET, VS_WAVE0000_DAT_SIZE, buf);
    vs_audio_samplesLoadBank(buf, 1);
    vs_main_freeHeapR(buf);
    buf = VS_HEAP_BYTES_R(wave_file, VS_WAVE0005_DAT_SIZE);
    vs_main_diskLoadAsset(VS_WAVE0005_DAT_ASSET, VS_WAVE0005_DAT_SIZE, buf);
    vs_audio_samplesLoadBank(buf, 1);
    vs_main_freeHeapR(buf);
    buf = VS_HEAP_BYTES_R(wave_file, VS_WAVE0200_DAT_SIZE);
    vs_main_diskLoadAsset(VS_WAVE0200_DAT_ASSET, VS_WAVE0200_DAT_SIZE, buf);
    vs_audio_samplesLoadSoundEffectBank(buf, 0, 1);
    vs_main_freeHeapR(buf);
    vs_main_diskLoadAsset(VS_EFFECT00_DAT_ASSET, VS_EFFECT00_DAT_SIZE, _sfxData);
    Sound_BindAkaoSfxBlob(_sfxData);
    vs_audio_nextSfxChannelGroup1 = 1;
    vs_audio_nextSfxChannelGroup7E = 2;
    vs_audio_nextSfxChannelGroup180 = 0x80;
    vs_audio_nextSfxChannelGroup200 = 0x200;
    vs_audio_nextSfxChannelGroupFF000 = 0x1000;
    vs_audio_nextSfxChannelGroupF00000 = 0x100000;
}

void vs_main_resetSound(void)
{
    int i;

    vs_main_soundData.currentMusicSlot = 0;
    vs_main_soundData.currentMusicData = NULL;
    vs_main_soundData.currentMusicId = 0xFFFF;
    vs_main_soundData.currentMusicHandle = 0xFFFF;
    vs_main_soundData.currentSfxId = 0;

    for (i = 0; i < 4; ++i) {
        vs_main_soundData.musicIds[i] = 0;
        vs_main_soundData.musicHandleBySlot[i] = 0xFFFF;
        vs_main_soundData.musicData[i] = NULL;
        vs_main_soundData.musicQueueSlot[i] = VS_DISC_READ_NONE;
    }

    for (i = 0; i < 3; ++i) {
        vs_main_soundData.sfxIds[i] = 0;
        vs_main_soundData.sfxData[i] = NULL;
        vs_main_soundData.sfxQueueSlot[i] = VS_DISC_READ_NONE;
    }

    for (i = 0; i < 3; ++i) {
        vs_main_soundData.sfxStreamData[i] = NULL;
        vs_main_soundData.unused[i] = NULL;
    }

    vs_main_soundData.soundFileId = 0;
    vs_main_soundData.soundData = NULL;
    vs_main_soundData.soundQueueSlot = VS_DISC_READ_NONE;
    vs_audio_nextSfxChannelGroup1 = 1;
    vs_audio_nextSfxChannelGroup7E = 2;
    vs_audio_nextSfxChannelGroup180 = 0x80;
    vs_audio_nextSfxChannelGroup200 = 0x200;
    vs_audio_nextSfxChannelGroupFF000 = 0x1000;
    vs_audio_nextSfxChannelGroupF00000 = 0x100000;
}

static void _loadClutTransition(int duration, int slot, u_short* sourceClut)
{
    int i;

    for (i = 0; i < 256; ++i) {
        u_short r = sourceClut[i] & 0x1F;
        u_short g = (sourceClut[i] & 0x3E0) >> 5;
        u_short b = (sourceClut[i] & 0x7C00) >> 10;

        struct ColorInfo* colors = _clutState.slots[slot].colorInfo;

        if (duration != 0) {
            colors[i].rindex = (r - colors[i].r) + 31;
            colors[i].gindex = (g - colors[i].g) + 31;
            colors[i].bindex = (b - colors[i].b) + 31;
        } else {
            colors[i].r = r;
            colors[i].g = g;
            colors[i].b = b;
            _clutBuffer[slot][i] = r + (g << 5) + (b << 10) + (colors[i].a << 15);
        }
    }

    if (duration != 0) {
        struct clutAnimState_t* state = &_clutState.slots[slot].animState;
        state->active = 1;
        state->frame = 0;
        state->tick = 0;
        state->speed = duration;
    } else {
        _clutState.slots[slot].animState.active = 0;
    }
}

/* ROOD_PC: a bank slot (0-13) given to a transition or transform, else refused and said once: the original wrote past the bank's
 * arrays (_clutState.slots, _clutBuffer), and its row would never be committed (uploadPending holds a bit a slot). */
static int _clutSlotInBank(int slot, const char* use)
{
    static int said;
    if (slot >= 0 && slot < 14)
        return 1;
    if (!said++) {
        extern void pc_log(const char*);
        char line[120];
        pc_format(line, sizeof line, "%s refused slot %d: the palette bank's slots are 0 to 13", use, slot);
        pc_log(line);
    }
    return 0;
}
void vs_main_loadClutTransition(
    int duration, int slot, u_short* sourceClut, int clutOffset)
{
    if (_clutState.active != 0 && _clutSlotInBank(slot, "vs_main_loadClutTransition")) {
#ifdef ROOD_PC
        roomDimSlots &= ~(1u << slot);
#endif
        _loadClutTransition(duration, slot, sourceClut + (clutOffset * 16));
        _clutState.uploadPending |= 1u << slot;
    }
}

static void _loadClutTransitionWithBase(
    int duration, int slot, u_short* sourceClut, int clutOffset) __attribute__((unused));
static void _loadClutTransitionWithBase(
    int duration, int slot, u_short* sourceClut, int clutOffset)
{
    int i;

    if (_clutState.active != 0) {
        vs_main_loadClutTransition(duration, slot, sourceClut, clutOffset);

        for (i = 0; i < 256; ++i) {
            _clutState.slots[slot].clutBase[i] = sourceClut[i];
        }
    }
}

static void _saveClutBase(int slot) __attribute__((unused));
static void _saveClutBase(int slot)
{
    int i;

    if (_clutState.active != 0) {
        for (i = 0; i < 256; ++i)
            _clutState.slots[slot].clutBase[i] = _clutBuffer[slot][i];
    }
}

static inline int _weightedLuminance(short g, short b, short r)
{
    return r * 2 + (g >> 5) * 3 + (b >> 10);
}

static void _transformClutSlot(
    int mode, int duration, int slot, int rOffset, short gOffset, short bOffset)
{
    int i;
    int gOffsetU = (u_short)gOffset;
    int bOffsetU = (u_short)bOffset;
    struct ColorInfo* colors = _clutState.slots[slot].colorInfo;

#ifdef ROOD_PC
    if ((unsigned)slot < 3) {
        unsigned bit = 1u << slot;
        roomRestoreSlots &= ~bit;
        roomDimSlots = mode == 13 ? roomDimSlots | bit : roomDimSlots & ~bit;
        if (mode == 8 && duration && vs_field_isInteractionPaused
            && _clutState.slots[slot].animState.transitionMode == 13)
            roomRestoreSlots |= bit;
    }
#endif

    for (i = 0; i < 256; ++i) {

        int r;
        int g;
        int b;
        short baseEntry = _clutState.slots[slot].clutBase[i];

        if ((colors[i].r + colors[i].g + colors[i].b + colors[i].a) != 0) {
            switch (mode) {
            case 1: {
                int rTmp = colors[i].r;
                int gTmp = colors[i].g;
                int bTmp = colors[i].b;
                r = rOffset + rTmp / 2;
                g = gOffsetU + gTmp / 2;
                b = bOffsetU + bTmp / 2;
                break;
            }
            case 2:
                r = rOffset + ((colors[i].r * 2) + (colors[i].g * 3) + colors[i].b) / 6;
                g = gOffsetU + ((colors[i].r * 2) + (colors[i].g * 3) + colors[i].b) / 6;
                b = bOffsetU + ((colors[i].r * 2) + (colors[i].g * 3) + colors[i].b) / 6;
                break;
            case 3:
                r = rOffset + ((colors[i].r * 2) + (colors[i].g * 3) + colors[i].b) / 12;
                g = gOffsetU + ((colors[i].r * 2) + (colors[i].g * 3) + colors[i].b) / 12;
                b = bOffsetU + ((colors[i].r * 2) + (colors[i].g * 3) + colors[i].b) / 12;
                break;
            case 4:
            case 9:
                r = rOffset + (baseEntry & 0x1F);
                g = gOffsetU + ((baseEntry & 0x3E0) >> 5);
                b = bOffsetU + ((baseEntry & 0x7C00) >> 10);
                break;
            case 5: {
                int tmp = 0x1F;
                r = rOffset + ((baseEntry & tmp) / 2);
                g = gOffsetU + ((baseEntry & 0x3E0) >> 5) / 2;
                b = bOffsetU + ((baseEntry & 0x7C00) >> 10) / 2;
                break;
            }
            case 6:
                r = rOffset
                  + _weightedLuminance(
                        baseEntry & 0x3E0, baseEntry & 0x7C00, baseEntry & 0x1F)
                        / 6;
                g = gOffsetU
                  + _weightedLuminance(
                        baseEntry & 0x3E0, baseEntry & 0x7C00, baseEntry & 0x1F)
                        / 6;
                b = bOffsetU
                  + _weightedLuminance(
                        baseEntry & 0x3E0, baseEntry & 0x7C00, baseEntry & 0x1F)
                        / 6;
                break;
            case 7:
                r = rOffset
                  + _weightedLuminance(
                        baseEntry & 0x3E0, baseEntry & 0x7C00, baseEntry & 0x1F)
                        / 12;
                g = gOffsetU
                  + _weightedLuminance(
                        baseEntry & 0x3E0, baseEntry & 0x7C00, baseEntry & 0x1F)
                        / 12;
                b = bOffsetU
                  + _weightedLuminance(
                        baseEntry & 0x3E0, baseEntry & 0x7C00, baseEntry & 0x1F)
                        / 12;
                break;
            case 8:
            case 15:
                r = baseEntry & 0x1F;
                g = (baseEntry & 0x3E0) >> 5;
                b = (baseEntry & 0x7C00) >> 10;
                break;
            case 11:
                _clutState.slots[slot].animState.transitionMode = 0;
                return;
            case 12: {
                int tmp = 0x1F;
                r = rOffset - (colors[i].r - tmp);
                g = gOffsetU - (colors[i].g - tmp);
                b = bOffsetU - (colors[i].b - tmp);
                break;
            }
            case 13: {
                int tmp = (baseEntry & 0x1F) * 3;
                if (tmp < 0) {
                    tmp += 3;
                }
                r = rOffset + (tmp >> 2);
                tmp = ((baseEntry & 0x3E0) >> 5) * 3;
                if (tmp < 0) {
                    tmp += 3;
                }
                g = gOffsetU + (tmp >> 2);
                tmp = ((baseEntry & 0x7C00) >> 10) * 3;
                if (tmp < 0) {
                    tmp += 3;
                }
                b = bOffsetU + (tmp >> 2);
                break;
            }
            default:
                r = colors[i].r + rOffset;
                g = colors[i].g + gOffsetU;
                b = colors[i].b + bOffsetU;
                break;
            }

            if ((short)r > 31) {
                r = 31;
            }
            if ((short)g > 31) {
                g = 31;
            }
            if ((short)b > 31) {
                b = 31;
            }
            if ((r << 16) <= 0) {
                r = 0;
            }
            if ((g << 16) <= 0) {
                g = 0;
            }
            if ((b << 16) <= 0) {
                b = 0;
            }
            if (((b | (r | g)) << 16) == 0) {
                b = 1;
            }
            if (duration != 0) {
                colors[i].rindex = ((r - colors[i].r) + 31);
                colors[i].gindex = ((g - colors[i].g) + 31);
                colors[i].bindex = ((b - colors[i].b) + 31);
            } else {
                colors[i].b = b;
                colors[i].r = r;
                colors[i].g = g;
                _clutBuffer[slot][i] = r + (g << 5) + (b << 10) + (colors[i].a << 15);
            }
        } else {
            colors[i].bindex = 31;
            colors[i].gindex = 31;
            colors[i].rindex = 31;
        }
    }
    if (duration != 0) {
        struct clutAnimState_t* p = &_clutState.slots[slot].animState;
        p->active = 1;
        p->frame = 0;
        p->tick = 0;
        p->speed = duration;
        p->transitionMode = mode;
        if (mode == 9) {
            p->transitionTargetR = rOffset;
            p->transitionTargetG = gOffsetU;
            p->transitionTargetB = bOffsetU;
        }
    } else {
        _clutState.slots[slot].animState.active = 0;
        _clutState.uploadPending |= 1u << slot;
    }
}

void vs_main_transformClutSlot(
    int mode, int duration, int slot, short rOffset, int gOffset, int bOffset)
{
    if (_clutState.active != 0 && _clutSlotInBank(slot, "vs_main_transformClutSlot")) {
        do {
            _transformClutSlot(mode, duration, slot, rOffset, gOffset, bOffset);
        } while (0);
    }
}

static inline int _shift_left(int arg0) { return arg0 << 0x10; }

void vs_render_setBackgroundGradientColors(int arg0, vs_render_ColorRgb8* arg1)
{
    int sp10[5];
    int i;

    if (_clutState.active != 0) {
        int (*temp_t6)[6] = _clutState.bgColors;
        for (i = 0; i < 5; ++i) {
            int r;
            int g;
            int b;
            r = _shift_left(arg1[i].r);
            g = _shift_left(arg1[i].g);
            b = _shift_left(arg1[i].b);

            if (arg0 != 0) {
                temp_t6[i][3] = ((int)(r - (temp_t6[i][0] & 0xFFFF0000)) / (arg0 * 2));
                temp_t6[i][4] = ((int)(g - (temp_t6[i][1] & 0xFFFF0000)) / (arg0 * 2));
                temp_t6[i][5] = ((int)(b - (temp_t6[i][2] & 0xFFFF0000)) / (arg0 * 2));
            } else {
                temp_t6[i][0] = r;
                temp_t6[i][1] = g;
                temp_t6[i][2] = b;
            }
        }
        if (arg0 != 0) {
            _clutState.bgAnimActive = 1;
            _clutState.bgAnimFrame = 0;
            _clutState.bgAnimTick = 0;
            _clutState.bgAnimSpeed = arg0;
            return;
        }
        _clutState.bgAnimActive = 0;

        for (i = 0; i < 5; ++i) {
            sp10[i] = ((temp_t6[i][0] / 65536) + ((temp_t6[i][1] / 65536) << 8))
                    + (((temp_t6[i][2] / 65536)) << 0x10);
        }
        vs_field_setRoomBackgroundColors(sp10);
    }
}

void vs_render_setBackgroundGradientBase(int arg0, vs_render_ColorRgb8* arg1)
{
    int i;

    if (_clutState.active != 0) {
        vs_render_setBackgroundGradientColors(arg0, arg1);
        for (i = 0; i < 5; ++i) {
            _clutState.backgroundBaseColors[i] = arg1[i];
        }
    }
}

void vs_render_transformBackgroundGradient(int arg0, int arg1, int arg2, int arg3, int arg4)
{
    int sp10[5];
    int temp_v0;
    int var_a1;
    int var_t0;
    int var_t1;
    int i;
    int (*p)[6] = _clutState.bgColors;

    for (i = 0; i < 5; ++i) {
        switch (arg0) {
        case 1:
            var_t1 = (p[i][0] / 2) + (arg2 << 0x10);
            var_t0 = p[i][1] / 2 + (arg3 << 0x10);
            var_a1 = (p[i][2] / 2) + (arg4 << 0x10);
            break;
        case 2:
            var_t1 = ((p[i][0] * 2) + (p[i][1] * 3) + p[i][2]) / 6 + (arg2 << 0x10);
            var_t0 = ((p[i][0] * 2) + (p[i][1] * 3) + p[i][2]) / 6 + (arg3 << 0x10);
            var_a1 = ((p[i][0] * 2) + (p[i][1] * 3) + p[i][2]) / 6 + (arg4 << 0x10);
            break;
        case 3:
            temp_v0 = ((p[i][0] * 2) + (p[i][1] * 3) + p[i][2]) / 12;
            var_t1 = temp_v0 + (arg2 << 0x10);
            var_t0 = temp_v0 + (arg3 << 0x10);
            var_a1 = temp_v0 + (arg4 << 0x10);
            break;
        case 4:
        case 9:
            var_t1 = (_clutState.backgroundBaseColors[i].r + arg2) << 0x10;
            var_t0 = (_clutState.backgroundBaseColors[i].g + arg3) << 0x10;
            var_a1 = (_clutState.backgroundBaseColors[i].b + arg4) << 0x10;
            break;
        case 5:
            var_t1 = (_clutState.backgroundBaseColors[i].r << 0xF) + (arg2 << 0x10);
            var_t0 = (_clutState.backgroundBaseColors[i].g << 0xF) + (arg3 << 0x10);
            var_a1 = (_clutState.backgroundBaseColors[i].b << 0xF) + (arg4 << 0x10);
            break;
        case 6: {
            int v1 = _clutState.backgroundBaseColors[i].g;
            int a0 = _clutState.backgroundBaseColors[i].b;
            int v0 = _clutState.backgroundBaseColors[i].r;
            var_a1 = v1 << 0x10;
            a0 <<= 0x10;
            v0 <<= 0x11;
            v1 <<= 0x11;
            v0 += v1 + var_a1;
            v0 += a0;
            var_t1 = v0 / 6 + (arg2 << 0x10);
            var_t0 = v0 / 6 + (arg3 << 0x10);
            var_a1 = v0 / 6 + (arg4 << 0x10);
        } break;
        case 7: {
            int v1 = _clutState.backgroundBaseColors[i].g;
            int a0 = _clutState.backgroundBaseColors[i].b;
            int v0 = _clutState.backgroundBaseColors[i].r;
            var_a1 = v1 << 0x10;
            a0 <<= 0x10;
            v0 <<= 0x11;
            v1 <<= 0x11;
            v0 += v1 + var_a1;
            v0 += a0;
            var_t1 = v0 / 12 + (arg2 << 0x10);
            var_t0 = v0 / 12 + (arg3 << 0x10);
            var_a1 = v0 / 12 + (arg4 << 0x10);
        } break;
        case 8:
            var_t1 = _clutState.backgroundBaseColors[i].r << 0x10;
            var_t0 = _clutState.backgroundBaseColors[i].g << 0x10;
            var_a1 = _clutState.backgroundBaseColors[i].b << 0x10;
            break;
        case 11:
            _clutState.bgTransitionMode = 0;
            return;
        case 0:
        default:
            var_t1 = p[i][0] + (arg2 << 0x10);
            var_t0 = p[i][1] + (arg3 << 0x10);
            var_a1 = p[i][2] + (arg4 << 0x10);
            break;
        }

        var_t1 &= 0xFFFF0000;
        var_t0 &= 0xFFFF0000;
        var_a1 &= 0xFFFF0000;

        if (var_t1 > 0xFF0000) {
            var_t1 = 0xFF0000;
        }
        if (var_t0 > 0xFF0000) {
            var_t0 = 0xFF0000;
        }
        if (var_a1 > 0xFF0000) {
            var_a1 = 0xFF0000;
        }
        if (var_t1 < 0) {
            var_t1 = 0;
        }
        if (var_t0 < 0) {
            var_t0 = 0;
        }
        if (var_a1 < 0) {
            var_a1 = 0;
        }
        if (arg1 != 0) {
            p[i][3] = (int)(var_t1 - (p[i][0] & 0xFFFF0000)) / (arg1 * 2);
            p[i][4] = (int)(var_t0 - (p[i][1] & 0xFFFF0000)) / (arg1 * 2);
            p[i][5] = (int)(var_a1 - (p[i][2] & 0xFFFF0000)) / (arg1 * 2);
        } else {
            p[i][0] = var_t1;
            p[i][1] = var_t0;
            p[i][2] = var_a1;
        }
    }

    if (arg1 != 0) {
        _clutState.bgAnimActive = 1;
        _clutState.bgAnimFrame = 0;
        _clutState.bgAnimTick = 0;
        _clutState.bgAnimSpeed = arg1;
        _clutState.bgTransitionMode = arg0;
        if (arg0 == 9) {
            _clutState.bgTransitionTargetR = arg2;
            _clutState.bgTransitionTargetG = arg3;
            _clutState.bgTransitionTargetB = arg4;
        }
    } else {
        _clutState.bgAnimActive = 0;
        for (i = 0; i < 5; ++i) {
            int temp_a1, var_v0, new_var;
            temp_v0 = p[i][0];

            if (temp_v0 < 0) {
                temp_v0 += 0xFFFF;
            }

            temp_a1 = (temp_v0 >> 0x10);
            var_v0 = p[i][1];

            if (var_v0 < 0) {
                var_v0 += 0xFFFF;
            }

            new_var = temp_a1 + ((var_v0 >> 0x10) << 8);
            temp_v0 = p[i][2];

            if (temp_v0 < 0) {
                temp_v0 += 0xFFFF;
            }
            sp10[i] = new_var + ((temp_v0 >> 0x10) << 0x10);
        }
        vs_field_setRoomBackgroundColors(sp10);
    }
}

void vs_render_requestBackgroundGradientTransform(int arg0, int arg1, int arg2, int arg3, int arg4)
{
    if (_clutState.active != 0) {
        vs_render_transformBackgroundGradient(arg0, arg1, arg2, arg3, arg4);
    }
}

void vs_render_setModelTint(int arg0, int arg1, vs_render_ColorRgb8* arg2)
{
    D_800F4538_unk58_2 sp10;
    vs_render_ModelColorFade* temp_t0;
    int temp_a1;
    int temp_t1;
    int temp_t2;
    int v0;
    int* temp_a3;

    if (_clutState.active == 0) {
        return;
    }

    temp_t0 = &_clutState.modelColorFades[arg1];
    temp_a3 = _clutState.modelColorFades[arg1].colorFixed;
    temp_a1 = _shift_left(arg2->r);
    temp_t1 = _shift_left(arg2->g);
    temp_t2 = _shift_left(arg2->b);

    if (arg0 != 0) {
        temp_a3[3] = ((int)(temp_a1 - (temp_a3[0] & 0xFFFF0000)) / (arg0 * 2));
        temp_a3[4] = ((int)(temp_t1 - (temp_a3[1] & 0xFFFF0000)) / (arg0 * 2));
        temp_a3[5] = ((int)(temp_t2 - (temp_a3[2] & 0xFFFF0000)) / (arg0 * 2));
    } else {
        temp_a3[0] = temp_a1;
        temp_a3[1] = temp_t1;
        temp_a3[2] = temp_t2;
    }
    if (arg0 != 0) {
        temp_t0->progress[0] = 1;
        temp_t0->progress[1] = 0;
        temp_t0->progress[2] = 0;
        temp_t0->progress[3] = arg0;
        return;
    }

    temp_t0->progress[0] = 0;
    sp10.red = (temp_a3[0] / 65536) - 64;
    sp10.green = (temp_a3[1] / 65536) - 64;
    sp10.blue = (temp_a3[2] / 65536) - 64;
    sp10.code = 0;

    if (arg1 != 0) {
        vs_actors_setActorFadeParameters(arg1 - 1, &sp10);
    } else {
        vs_field_setRoomTint(&sp10, temp_t0->blendParams[3] >> 2);
    }
}

static void vs_render_setModelTintBase(int arg0, int arg1, vs_render_ColorRgb8* arg2)
{
    if (_clutState.active != 0) {
        vs_render_setModelTint(arg0, arg1, arg2);
        _clutState.modelColorFades[arg1].baseColor = *arg2;
    }
}

void vs_render_transformModelTint(int arg0, int arg1, int arg2, int arg3, int arg4, int arg5)
{
    D_800F4538_unk58_2 sp10;
    short var_t4;
    int var_a1;
    int var_a2;
    int var_t0;
    int var_v0;
    int var_v1;
    vs_render_ModelColorFade* t1 = &_clutState.modelColorFades[arg2];
    int* t2 = t1->colorFixed;

    var_t4 = 0;
    switch (arg0) {
    case 1:
        var_a1 = (t2[0] / 2) + (arg3 << 16);
        var_t0 = (t2[1] / 2) + (arg4 << 16);
        var_a2 = (t2[2] / 2) + (arg5 << 16);
        break;
    case 2:
        var_t4 = 0x4000;
        var_a1 = ((t2[0] * 2) + (t2[1] * 3) + t2[2]) / 6 + (arg3 << 0x10);
        var_t0 = ((t2[0] * 2) + (t2[1] * 3) + t2[2]) / 6 + (arg4 << 0x10);
        var_a2 = ((t2[0] * 2) + (t2[1] * 3) + t2[2]) / 6 + (arg5 << 0x10);
        break;
    case 3:
        var_t4 = 0x4000;
        var_v1 = ((t2[0] * 2) + (t2[1] * 3) + t2[2]) / 12;
        var_a1 = var_v1 + (arg3 << 0x10);
        var_t0 = var_v1 + (arg4 << 0x10);
        var_a2 = var_v1 + (arg5 << 0x10);
        break;
    case 4:
    case 9:
        var_a1 = (t1->baseColor.r + arg3) << 0x10;
        var_t0 = (t1->baseColor.g + arg4) << 0x10;
        var_a2 = (t1->baseColor.b + arg5) << 0x10;
        break;
    case 5:
        var_t4 = 0x4000;
        var_a1 = (t1->baseColor.r << 0xF) + (arg3 << 0x10);
        var_t0 = (t1->baseColor.g << 0xF) + (arg4 << 0x10);
        var_a2 = (t1->baseColor.b << 0xF) + (arg5 << 0x10);
        break;
    case 6:
        var_t4 = 0x4000;
        {
            int v1 = t1->baseColor.g;
            int a0 = t1->baseColor.b;
            int v0 = t1->baseColor.r;
            var_a2 = v1 << 0x10;
            a0 <<= 0x10;
            v0 <<= 0x11;
            v1 <<= 0x11;
            v0 += v1 + var_a2;
            v0 += a0;
            var_a1 = v0 / 6 + (arg3 << 0x10);
            var_t0 = v0 / 6 + (arg4 << 0x10);
            var_a2 = v0 / 6 + (arg5 << 0x10);
        }
        break;
    case 7:
        var_t4 = 0x4000;
        {
            int v1 = t1->baseColor.g;
            int a0 = t1->baseColor.b;
            int v0 = t1->baseColor.r;
            var_a2 = v1 << 0x10;
            a0 <<= 0x10;
            v0 <<= 0x11;
            v1 <<= 0x11;
            v0 += v1 + var_a2;
            v0 += a0;
            var_a1 = v0 / 12 + (arg3 << 0x10);
            var_t0 = v0 / 12 + (arg4 << 0x10);
            var_a2 = v0 / 12 + (arg5 << 0x10);
        }
        break;
    case 8:
    case 15:
        var_a1 = t1->baseColor.r << 0x10;
        var_t0 = t1->baseColor.g << 0x10;
        var_a2 = t1->baseColor.b << 0x10;
        break;
    case 11:
        t1->progress[4] = 0;
        return;
    default:
        var_a1 = t2[0] + (arg3 << 0x10);
        var_t0 = t2[1] + (arg4 << 0x10);
        var_a2 = t2[2] + (arg5 << 0x10);
        break;
    }
    var_a1 = var_a1 & 0xFFFF0000;
    var_t0 = var_t0 & 0xFFFF0000;
    var_a2 = var_a2 & 0xFFFF0000;

    if (var_a1 > 0x800000) {
        var_a1 = 0x800000;
    }
    if (var_t0 > 0x800000) {
        var_t0 = 0x800000;
    }
    if (var_a2 > 0x800000) {
        var_a2 = 0x800000;
    }
    if (var_a1 < 0) {
        var_a1 = 0;
    }
    if (var_t0 < 0) {
        var_t0 = 0;
    }
    if (var_a2 < 0) {
        var_a2 = 0;
    }
    if (arg1 != 0) {
        t2[3] = ((int)(var_a1 - (t2[0] & 0xFFFF0000)) / (arg1 * 2));
        t2[4] = ((int)(var_t0 - (t2[1] & 0xFFFF0000)) / (arg1 * 2));
        t2[5] = ((int)(var_a2 - (t2[2] & 0xFFFF0000)) / (arg1 * 2));
        t1->blendParams[4] = ((var_t4 - t1->blendParams[3]) / (arg1 * 2));
    } else {
        t2[0] = var_a1;
        t2[1] = var_t0;
        t2[2] = var_a2;
        t1->blendParams[3] = var_t4;
    }
    var_v0 = 1;
    if (arg1 != 0) {
        t1->progress[0] = 1;
        t1->progress[1] = 0;
        t1->progress[2] = 0;
        t1->progress[3] = arg1;
        t1->progress[4] = arg0;
        if (arg0 == 9) {
            t1->blendParams[0] = arg3;
            t1->blendParams[1] = arg4;
            t1->blendParams[2] = arg5;
        }
    } else {
        t1->progress[0] = 0;
        var_v0 = t2[0] >> 0x10;
        if (t2[0] < 0) {
            var_v1 = t2[0] + 0xFFFF;
            var_v0 = var_v1 >> 0x10;
        }
        sp10.red = var_v0 - 0x40;
        var_v0 = t2[1] >> 0x10;
        if (t2[1] < 0) {
            var_v1 = t2[1] + 0xFFFF;
            var_v0 = var_v1 >> 0x10;
        }
        sp10.green = var_v0 - 0x40;
        var_v0 = t2[2] >> 0x10;
        if (t2[2] < 0) {
            var_v1 = t2[2] + 0xFFFF;
            var_v0 = var_v1 >> 0x10;
        }
        sp10.blue = var_v0 - 0x40;
        sp10.code = 0;
        if (arg2 != 0) {
            vs_actors_setActorFadeParameters(arg2 - 1, &sp10);
        } else {
            vs_field_setRoomTint(&sp10, ((u_short)t1->blendParams[3] << 0x10) >> 0x12);
        }
    }
}

void vs_render_requestModelTintTransform(int arg0, int arg1, int arg2, int arg3, int arg4, int arg5)
{
    if (_clutState.active != 0) {
        vs_render_transformModelTint(arg0, arg1, arg2, arg3, arg4, arg5);
    }
}

void vs_render_updateBackgroundGradientTransition(void)
{
    int sp18[5];
    int i;
    int var_v0;
    int new_var;
    int new_var2;
    int var_v1;
    int (*t1)[6];

    if (_clutState.bgAnimActive == 0) {
        return;
    }

    t1 = _clutState.bgColors;

    for (i = 0; i < 5; ++i) {
        t1[i][0] += t1[i][3];
        t1[i][1] += t1[i][4];
        t1[i][2] += t1[i][5];
    }

    for (i = 0; i < 5; ++i) {
        var_v1 = t1[i][0];
        if (var_v1 < 0) {
            var_v1 += 0xFFFF;
        }
        var_v0 = t1[i][1];
        new_var2 = var_v1 >> 16;
        if (var_v0 < 0) {
            var_v0 += 0xFFFF;
        }
        var_v1 = t1[i][2];
        new_var = new_var2 + ((var_v0 >> 16) << 8);
        if (var_v1 < 0) {
            var_v1 += 0xFFFF;
        }
        sp18[i] = new_var + ((var_v1 >> 16) << 16);
    }
    vs_field_setRoomBackgroundColors(sp18);
    _clutState.bgAnimFrame += 1;
    if (_clutState.bgAnimFrame >= (_clutState.bgAnimSpeed * 2)) {
        if (_clutState.bgTransitionMode == 9) {
            vs_render_transformBackgroundGradient(4, _clutState.bgAnimSpeed, _clutState.bgTransitionTargetR / 2,
                _clutState.bgTransitionTargetG / 2, _clutState.bgTransitionTargetB / 2);
            _clutState.bgTransitionMode = 10;
            return;
        }
        if (_clutState.bgTransitionMode == 10) {
            vs_render_transformBackgroundGradient(9, _clutState.bgAnimSpeed, _clutState.bgTransitionTargetR,
                _clutState.bgTransitionTargetG, _clutState.bgTransitionTargetB);
            _clutState.bgTransitionMode = 9;
            return;
        }
        _clutState.bgAnimActive = 0;
    }
}

void vs_render_updateModelTintTransitions(void)
{
    D_800F4538_unk58_2 sp18;
    int i;
    int var_v0;
    vs_render_ModelColorFade* p = _clutState.modelColorFades;

    for (i = 0; i < 17; ++i) {
        int* a2 = p[i].colorFixed;
        if (p[i].progress[0] != 0) {
            a2[0] += a2[3];
            a2[1] += a2[4];
            a2[2] += a2[5];

            var_v0 = a2[0];
            if (var_v0 < 0) {
                var_v0 += 0xFFFF;
            }
            sp18.red = (var_v0 >> 16) - 0x40;
            var_v0 = a2[1];
            if (var_v0 < 0) {
                var_v0 += 0xFFFF;
            }
            sp18.green = (var_v0 >> 16) - 0x40;
            var_v0 = a2[2];
            if (var_v0 < 0) {
                var_v0 += 0xFFFF;
            }
            sp18.blue = (var_v0 >> 16) - 0x40;
            sp18.code = 0;

            if (i != 0) {
                vs_actors_setActorFadeParameters(i - 1, &sp18);
            } else {
                p[0].blendParams[3] += p[0].blendParams[4];
                vs_field_setRoomTint(&sp18, p[0].blendParams[3] >> 2);
            }
            ++p[i].progress[1];
            if (p[i].progress[1] >= (p[i].progress[3] * 2)) {
                if (p[i].progress[4] == 9) {
                    vs_render_requestModelTintTransform(4, p[i].progress[3], i, p[i].blendParams[0] / 2, p[i].blendParams[1] / 2,
                        p[i].blendParams[2] / 2);
                    p[i].progress[4] = 10;
                } else if (p[i].progress[4] == 10) {
                    vs_render_transformModelTint(
                        9, p[i].progress[3], i, p[i].blendParams[0], p[i].blendParams[1], p[i].blendParams[2]);
                    p[i].progress[4] = 9;
                } else if (p[i].progress[4] == 14) {
                    vs_render_transformModelTint(15, p[i].progress[3], i, 0, 0, 0);
                    p[i].progress[4] = 15;
                } else {
                    p[i].progress[0] = 0;
                }
            }
        }
    }
}

#ifdef ROOD_PC
/* Set when the palette update advances the room's dim before the next upload. */
static int roomDimUpload __attribute__((section(".data.rood_host")));
#endif

void vs_render_updateClutTransitions(void)
{
    int i;
    int j;
    u_int var_t5;
    u_short g;
    u_short r;
    u_short b;
    struct ColorInfo* index;
    int c;

    for (i = 0; i < 14; ++i) {
        if (_clutState.slots[i].animState.active == 0) {
            continue;
        }
        if (++_clutState.slots[i].animState.tick
            >= (_clutState.slots[i].animState.speed / 8)) {

            _clutState.slots[i].animState.tick = 0;
            _clutState.uploadPending |= 1u << i; /* (this slot's colours step) */
#ifdef ROOD_PC
            if (i < 3 && (_clutState.slots[i].animState.transitionMode == 13
                    || (_clutState.slots[i].animState.transitionMode == 8 && (roomRestoreSlots & (1u << i)))))
                roomDimUpload = 1;
#endif

            if (_clutState.slots[i].animState.speed >= 8) {
                var_t5 = 1;
                c = _clutState.slots[i].animState.frame;
                index = _clutState.slots[i].colorInfo;
                for (j = 0; j < 256; ++j) {
                    if ((index[j].r + index[j].g + index[j].b) == 0) {
                        continue;
                    }
                    r = index[j].r + _animOffset16[index[j].rindex][c];
                    g = index[j].g + _animOffset16[index[j].gindex][c];
                    b = index[j].b + _animOffset16[index[j].bindex][c];
                    if (((b | (r | g)) << 16) == 0) {
                        b = 1;
                    }
                    index[j].g = g;
                    index[j].b = b;
                    index[j].r = r;
                    _clutBuffer[i][j] = r + (g << 5) + (b << 10) + (index[j].a << 15);
                }
            } else if (_clutState.slots[i].animState.speed >= 4) {
                var_t5 = 2;
                c = _clutState.slots[i].animState.frame;
                index = _clutState.slots[i].colorInfo;
                for (j = 0; j < 256; ++j) {
                    if ((index[j].r + index[j].g + index[j].b) == 0) {
                        continue;
                    }
                    r = index[j].r + _animOffset8[index[j].rindex][c];
                    g = index[j].g + _animOffset8[index[j].gindex][c];
                    b = index[j].b + _animOffset8[index[j].bindex][c];
                    if (((b | (r | g)) << 16) == 0) {
                        b = 1;
                    }
                    index[j].r = r;
                    index[j].g = g;
                    index[j].b = b;
                    _clutBuffer[i][j] = r + (g << 5) + (b << 10) + (index[j].a << 15);
                }
            } else if (_clutState.slots[i].animState.speed >= 2) {
                var_t5 = 4;
                c = _clutState.slots[i].animState.frame;
                index = _clutState.slots[i].colorInfo;
                for (j = 0; j < 256; ++j) {
                    if ((index[j].r + index[j].g + index[j].b) == 0) {
                        continue;
                    }
                    r = index[j].r + _animOffset4[index[j].rindex][c];
                    g = index[j].g + _animOffset4[index[j].gindex][c];
                    b = index[j].b + _animOffset4[index[j].bindex][c];
                    if (((b | (r | g)) << 16) == 0) {
                        b = 1;
                    }
                    index[j].r = r;
                    index[j].g = g;
                    index[j].b = b;
                    _clutBuffer[i][j] = r + (g << 5) + (b << 10) + (index[j].a << 15);
                }
            } else {
                var_t5 = 8;
                c = _clutState.slots[i].animState.frame;
                index = _clutState.slots[i].colorInfo;
                for (j = 0; j < 256; ++j) {
                    if ((index[j].r + index[j].g + index[j].b) == 0) {
                        continue;
                    }
                    r = index[j].r + _animOffset2[index[j].rindex][c];
                    g = index[j].g + _animOffset2[index[j].gindex][c];
                    b = index[j].b + _animOffset2[index[j].bindex][c];
                    if (((b | (r | g)) << 16) == 0) {
                        b = 1;
                    }
                    index[j].r = r;
                    index[j].g = g;
                    index[j].b = b;
                    _clutBuffer[i][j] = r + (g << 5) + (b << 10) + (index[j].a << 15);
                }
            }
            if (++_clutState.slots[i].animState.frame >= (16 / var_t5)) {
                if (_clutState.slots[i].animState.transitionMode == 9) {
                    _transformClutSlot(4, _clutState.slots[i].animState.speed, i,
                        _clutState.slots[i].animState.transitionTargetR / 2,
                        _clutState.slots[i].animState.transitionTargetG / 2,
                        _clutState.slots[i].animState.transitionTargetB / 2);
                    _clutState.slots[i].animState.transitionMode = 10;
                } else if (_clutState.slots[i].animState.transitionMode == 10) {
                    _transformClutSlot(9, _clutState.slots[i].animState.speed, i,
                        _clutState.slots[i].animState.transitionTargetR,
                        _clutState.slots[i].animState.transitionTargetG,
                        _clutState.slots[i].animState.transitionTargetB);
                    _clutState.slots[i].animState.transitionMode = 9;
                } else if (_clutState.slots[i].animState.transitionMode == 14) {
                    _transformClutSlot(
                        15, _clutState.slots[i].animState.speed, i, 0, 0, 0);
                    _clutState.slots[i].animState.transitionMode = 15;
                } else {
                    _clutState.slots[i].animState.active = 0;
                }
            }
        }
    }
}

static void vs_render_stopClutTransition(int arg0) { _clutState.slots[arg0].animState.active = 0; }

void vs_main_loadClut(u_short const* img, u_int slot, u_int colorOffset, u_int count)
{
    RECT rect;
    u_short px;
    u_int i;
    struct ColorInfo* dst;

    if (slot >= 14) {
        setRECT(&rect, colorOffset + 768, slot + 224, count, 1);
        pc_palette_upload(&rect, (u_long*)img, "main.palette_row");
        return;
    }

    if (_clutState.slots[slot].locked == 0) {
        _clutState.slots[slot].animState.active = 0;
#ifdef ROOD_PC
        roomDimSlots &= ~(1u << slot);
#endif
        for (i = 0; i < count; ++i) {
            px = img[i];
            dst = &_clutState.slots[slot].colorInfo[colorOffset + i];
            _clutBuffer[slot][colorOffset + i] = px;
            _clutState.slots[slot].clutBase[colorOffset + i] = px;
            dst->r = (px & 0x1F);
            dst->g = ((px & 0x3E0) >> 5);
            dst->b = ((px & 0x7C00) >> 10);
            dst->a = ((px & 0x8000) >> 15);
        }
        _clutState.uploadPending |= 1u << slot;
    }
}

void vs_render_transformClutBase(int mode, u_short* srcClut, int slot, short rOffset, short gOffset,
    short bOffset, int arg6)
{
    int i;
    int new_var;
    int new_var2;
    int new_var3;
    short r;
    short g;
    short b;
    short value;
    u_short stp;

    if (!_clutSlotInBank(slot, "vs_render_transformClutBase"))
        return;
    for (i = 0; i < 256; ++i) {
        value = srcClut[i];
        if (value != 0) {
            switch (mode) {
            case 5:
                r = rOffset + (value & 0x1F) / 2;
                g = gOffset + ((value & 0x3E0) >> 5) / 2;
                b = bOffset + ((value & 0x7C00) >> 10) / 2;
                break;

            case 6:
                new_var = value & 0x1F;
                new_var2 = (value & 0x3E0) >> 5;
                new_var3 = (value & 0x7C00) >> 10;
                r = rOffset + ((new_var * 2) + (new_var2 * 3) + new_var3) / 6;
                g = gOffset + ((new_var * 2) + (new_var2 * 3) + new_var3) / 6;
                b = bOffset + ((new_var * 2) + (new_var2 * 3) + new_var3) / 6;
                break;

            case 7:
                new_var = value & 0x1F;
                new_var2 = (value & 0x3E0) >> 5;
                new_var3 = (value & 0x7C00) >> 10;
                r = rOffset + ((new_var * 2) + (new_var2 * 3) + new_var3) / 12;
                g = gOffset + ((new_var * 2) + (new_var2 * 3) + new_var3) / 12;
                b = bOffset + ((new_var * 2) + (new_var2 * 3) + new_var3) / 12;
                break;

            case 0:
            default:
                r = rOffset + (value & 0x1F);
                g = gOffset + ((value & 0x3E0) >> 5);
                b = bOffset + ((value & 0x7C00) >> 10);
                break;
            }

        } else {
            r = value & 0x1F;
            g = (value & 0x3E0) >> 5;
            b = (value & 0x7C00) >> 10;
        }

        stp = value;
        stp >>= 15;

        if (r >= 32) {
            r = 31;
        }
        if (g >= 32) {
            g = 31;
        }
        if (b >= 32) {
            b = 31;
        }
        if ((r << 16) < 1) {
            r = 0;
        }
        if ((g << 16) <= 0) {
            g = 0;
        }
        if ((b << 16) <= 0) {
            b = 0;
        }

        if ((((r | g | b) << 16) == 0) && (value & 0x7FFF)) {
            b = 1;
        }

        if (arg6 != 0) {
            _clutBuffer[slot][i] = r + (g << 5) + (b << 10) + (stp << 15);

            if (_clutState.slots[slot].animState.active == 0) {
                struct ColorInfo* colors = &_clutState.slots[slot].colorInfo[i];
                colors->r = r;
                colors->g = g;
                colors->b = b;
                colors->a = stp;
            }
        }

        _clutState.slots[slot].clutBase[i] = r + (g << 5) + (b << 10) + (stp << 15);
    }

    _clutState.uploadPending |= 1u << slot;
}

void vs_render_offsetClutBase(u_short* srcClut, int slot, u_short rOffset, u_short gOffset,
    u_short bOffset, int arg5)
{
    vs_render_transformClutBase(8, srcClut, slot, rOffset, gOffset, bOffset, arg5);
}

void vs_render_captureRoomBackgroundColors(void)
{
    int i;
    int (*bgColors)[6] = _clutState.bgColors;
    int* var_v1 = vs_field_roomBackgroundColors();

    for (i = 0; i < 5; ++i) {
        _clutState.backgroundBaseColors[i].r = var_v1[i];
        _clutState.backgroundBaseColors[i].g = (var_v1[i] & 0xFF00) / 256;
        _clutState.backgroundBaseColors[i].b = (var_v1[i] & 0xFF0000) / 65536;

        bgColors[i][0] = (var_v1[i] & 0xFF) << 16;
        bgColors[i][1] = (var_v1[i] & 0xFF00) << 8;
        bgColors[i][2] = var_v1[i] & 0xFF0000;
    }
}

/* The owner of a bank slot's row, by its slot (pc/docs/plans/2026-12-25-t5-image-allocator.md "The palette rows by owner"). */
static const char* _bankOwner(int slot)
{
    return slot < 3 ? "room.palette" : slot == 3 ? "picture.palette" : slot < 13 ? "actor.palette" : "gimmick.palette";
}
/* ROOD_PC: a state put back (a save state, a rewind, an engine reload resumed: draw_items.c pc_frame_restored): every row goes at the next
 * commit, whatever the restored uploadPending says (a state made before the bank went by owner held 1 for "the whole bank"). Host data:
 * out of save states and the state hash; the commit clears uploadPending as it always did, so the game's state is the same after it. */
static int bankRestored __attribute__((section(".data.rood_host")));
void vs_main_clutRestored(void) { bankRestored = 1; }
void vs_main_commitClut(void)
{
    RECT rect;
#ifdef ROOD_PC
    if (bankRestored)
        _clutState.uploadPending |= 0x3FFF, bankRestored = 0;
#endif
#ifdef ROOD_PC
    float level = pc_option_peek_level ? pc_option_peek_level() : 0.0f;
    if (roomDimSlots == 0)
        level = 0.0f; /* (nothing dimmed: the room is as in play) */
    if (level != peekRoomLevel) { /* the preview fading the room's dim out or back in: a new palette this frame */
        peekRoomLevel = level;
        _clutState.uploadPending |= roomDimSlots & 7u;
        roomDimUpload = 1;
    }
#endif

    /* ROOD_PC: each slot's row by itself, when its colours changed, named by its owner (the slots a bit each of uploadPending): the room's
     * rows (0-2), the pictures' and menus' (3), the actors' and their weapons' (4-12), the gimmicks' (13). */
    for (int slot = 0; slot < 14 && _clutState.uploadPending != 0; ++slot) {
        if (!(_clutState.uploadPending & (1u << slot)))
            continue;
        _clutState.uploadPending &= ~(1u << slot);
        setRECT(&rect, 768, 224 + slot, 256, 1);
#ifdef ROOD_PC
        const u_short* palette = _clutBuffer[slot];
        pc_upload_role role = slot < 3 && roomDimUpload ? PC_UPLOAD_ROOM_DIM : PC_UPLOAD_TEXTURE;
        if (slot < 3 && peekRoomLevel > 0.0f && (roomDimSlots & (1u << slot))) { /* each dimmed channel that far back to the base palette (what the game's own restore goes to) */
            for (int i = 0; i < 256; i++) {
                unsigned dim = _clutBuffer[slot][i], base = _clutState.slots[slot].clutBase[i], out = dim & 0x8000;
                for (int shift = 0; shift < 15; shift += 5) {
                    float d = (float)((dim >> shift) & 31), b = (float)((base >> shift) & 31);
                    out |= (unsigned)(d + (b - d) * peekRoomLevel + 0.5f) << shift;
                }
                peekRoomClut[slot][i] = (u_short)out;
            }
            palette = peekRoomClut[slot];
        }
        pc_surface_upload(&rect, palette, role, PC_IMAGE_PALETTE, _bankOwner(slot));
#else
        pc_palette_upload(&rect, (u_long*)_clutBuffer[slot], _bankOwner(slot));
#endif
    }
#ifdef ROOD_PC
    roomDimUpload = 0;
#endif
}

void vs_main_setClutState(int active) { _clutState.active = active; }

void vs_main_clutInit(void)
{
    int i;

    _clutState.uploadPending = 0x3FFF; /* ROOD_PC: every row, as the whole bank went at the next change (the actors' rows kept across a room's load) */
    _clutState.active = 1;

    for (i = 0; i < 14; ++i) {
        _clutState.slots[i].locked = 0;
        _clutState.slots[i].animState.active = 0;
        _clutState.slots[i].animState.transitionMode = 0;
    }

#ifdef ROOD_PC
    roomRestoreSlots = 0;
#endif
    _clutState.bgAnimActive = 0;
    _clutState.bgTransitionMode = 0;

    for (i = 0; i < 17; ++i) {
        _clutState.modelColorFades[i].progress[0] = 0;
        _clutState.modelColorFades[i].progress[4] = 0;
        _clutState.modelColorFades[i].blendParams[3] = 0;
        *((int*)&_clutState.modelColorFades[i].baseColor) = 0x404040;
        _clutState.modelColorFades[i].colorFixed[2] = 0x400000;
        _clutState.modelColorFades[i].colorFixed[1] = 0x400000;
        _clutState.modelColorFades[i].colorFixed[0] = 0x400000;
    }
}

static void _asmNop(void)
{
}

void vs_main_nop9(int arg0 __attribute__((unused)), int arg1 __attribute__((unused))) { }

void vs_main_nop10(int arg0 __attribute__((unused)), int arg1 __attribute__((unused))) { }

static void nop11(void) { }

void vs_main_memcpy(void* dest, void* src, u_int sz)
{
    u_int* out = dest;
    u_int* in = src;
    u_int words = sz >> 2;
    while (words--) {
        *out++ = *in++;
    }
}

void vs_main_bzero(void* dest, int sz)
{
    u_int* out = dest;
    u_int words = ((u_int)sz & 0xFFFC) >> 2;
    while (words--) {
        *out++ = 0;
    }
}

static void nop12(void) { }
