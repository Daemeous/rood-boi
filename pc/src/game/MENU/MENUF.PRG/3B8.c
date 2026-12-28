#include "pc/src/fixed_angle.h"
#include "pc/src/snapshot.h"
#define ROOD_UI_TRACED_GAME_ONLY
#include "pc/src/ui_traced.h"
#include "common.h"
#include "pc/src/game/SLUS_010.40/main.h"
#include "pc/src/game/SLUS_010.40/31724.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "build/src/include/lbas.h"
#include "build/src/include/asset_ids.h"
#include "gpu.h"
#define PC_LEAF_TABLE 1 /* (the leaves' items are placed in the frame's ordering table: menufLeaf.h) */
#include "pc/src/game/menufLeaf.h"
/* The leaves renderTextures.h defines (included further down), used before it. */
static void _renderTextureFadeInTint(int, int, int, P_CODE[]);
static void _renderTexturePopIn(int, int, int, P_CODE*);
static void _renderTextureWipe(int, int, int, P_CODE*, int);
#include <stdio.h>
#include "pc/src/pad_input.h"
#include "pc/src/game_random.h"
#include <string.h>
#include <abs.h>

typedef struct {
    short stat;
    short amount;
} _buffReels_t;

static int _initMenu(void);
static int _execMenu(void);

#ifdef ROOD_PC
#include "pc/src/classic/classic_hook.h"
#include "pc/src/hud/ui_damage.h"
/* The classic look drawn in Lua (classic_hook.h): MENUF's two calls wrapped (_pcInitMenu, _pcExecMenu, below). */
static int _pcInitMenu(void);
static int _pcExecMenu(void);
#define _initMenu _pcInitMenu
#define _execMenu _pcExecMenu
#endif

int vs_menuF_exec(u_char* state)
{
    switch (*state) {
    case 0:
        *state = 1;
        // Fallthrough
    case 1:
        *state += (_initMenu() != 0);
        break;
    case 2:
        if (_execMenu() != 0) {
            *state = 0;
            return 1;
        }
        break;
    }
    return 0;
}

#ifdef ROOD_PC
#undef _initMenu
#undef _execMenu
#endif

#include "../unused_vertices.h"

enum _disFileIndices { rankDis, timeDis, attackDis, iqDis, escDis };
static void _disWriteSheet(int file, int sheet, TIM_IMAGE* tim);
static void _disWritePalette(int file, TIM_IMAGE* tim, int colours);

static vs_main_AssetFile const _disFiles[] = { { VS_RANK_DIS_ASSET, VS_RANK_DIS_SIZE },
    { VS_TIME_DIS_ASSET, VS_TIME_DIS_SIZE }, { VS_ATTACK_DIS_ASSET, VS_ATTACK_DIS_SIZE },
    { VS_IQ_DIS_ASSET, VS_IQ_DIS_SIZE }, { VS_ESC_DIS_ASSET, VS_ESC_DIS_SIZE } };

static int _initCongratulationsScreen(void);
static int _initTimeAttackStart(void);
static int _initTimeAttackEnd(void);
static void _addHealBonus(void);
static void _nop2(void);
static int _initCubePuzzleStart(void);
static int _initCubePuzzleEnd(void);
static int _initCubePuzzleQuit(void);

int _initMenu(void)
{
    int ret;

    switch (vs_main_stateFlags.menuFSubmenu) {
    case 0:
        ret = _initCongratulationsScreen();
        break;

    case 1:
        ret = _initTimeAttackStart();
        break;

    case 2:
        ret = _initTimeAttackEnd();
        break;

    case 3:
        _addHealBonus();
        _nop2();

        ret = 1;
        break;

    case 4:
        ret = _initCubePuzzleStart();
        break;

    case 5:
        ret = _initCubePuzzleEnd();
        break;

    case 6:
        ret = _initCubePuzzleQuit();
        break;
    }

    return ret;
}

static void vs_menu_resultsQueueResultsMusic(void);
static int _getTotalStrength(void);
static int _getTotalIntelligence(void);
static int _getTotalAgility(void);
static void _calculateScore(void);
static void _determineRank(void);

static u_int _buffReelSelection;
static int _rank;
static int _clearCount;
static u_int _score;
static u_int _mapCompletion;
static u_int _elementAnimationState;
static int _buffReelIndex;
static int _onScreenMapCompletion;
static int _onScreenScore;
static int _screenTimer;
static int _screenState;

int _initCongratulationsScreen(void)
{
    static vs_main_DiscRead cdSlot;
    static void* timData;
    PC_SNAPSHOT_POINTERS(timData, 1);

    int i;

    if (vs_battle_submenuState == 0) {

        vs_render_reserveTexturePages(0x1D, 3, 5);

        timData = VS_HEAP_BYTES_R(tim_file, _disFiles[rankDis].size);
        cdSlot = vs_main_allocateAssetFileSlot(&_disFiles[rankDis]);

        vs_main_cdEnqueue(cdSlot, timData);

        ++vs_battle_submenuState;

    } else if (vs_battle_submenuState == 1) {
        /* (the file is in: a read is in when it is queued; the step stays, as the original's poll) */
        for (i = 0; i < 3; ++i) {
            TIM_IMAGE tim;

            vs_battle_parseTim(timData + i * 0x8220, &tim);

            if (tim.paddr != NULL) {
                _disWriteSheet(rankDis, i, &tim);
            }

            if (i == 0) {
                if (tim.caddr != NULL) {
                    tim.caddr[0] = 0;

                    _disWritePalette(rankDis, &tim, 128);
                }
            }
        }

        vs_main_freeCdQueueSlot(cdSlot);
        vs_menu_resultsQueueResultsMusic();

        ++vs_battle_submenuState;
    } else {
        vs_main_clearMusicLoadQueue(); /* (the music's reads: in when queued, no wait) */
        int strength;
        int intelligence;
        int agility;
        int mapCompletion;
        u_int chestsOpened;

        vs_audio_playMusicSlot(2, 0x7F, 0);
        vs_main_freeHeapR(timData);
        timData = NULL;

        _onScreenMapCompletion = 0;
        _onScreenScore = 0;
        _screenTimer = 0;
        _screenState = 0;
        _elementAnimationState = 0;
        _buffReelSelection = (vs_main_nextRandom15() & 0xF0) | 8;

        strength = _getTotalStrength();
        intelligence = _getTotalIntelligence();
        agility = _getTotalAgility();

        if ((intelligence >= strength) && (agility >= strength)) {
            _buffReelIndex = 0;
        } else if (strength >= intelligence) {
            if (agility >= intelligence) {
                _buffReelIndex = 1;
            } else {
                _buffReelIndex = 2;
            }
        } else {
            _buffReelIndex = 2;
        }

        vs_battle_submenuState = 0;

        _addHealBonus();

        _clearCount = vs_main_stateFlags.clearCount;

        if (vs_main_mapStatus.roomFlags[1] & 0x800000) {
            vs_main_mapStatus.roomFlags[1] |= 0x400000;
        }

        mapCompletion = 0;

        for (i = 0; i < 16; ++i) {
            int flag;
            for (flag = 0; flag < 32; ++flag) {
                int v = 1;
                if (vs_main_mapStatus.roomFlags[i] & vs_battle_mapCompletionFlags[i]
                    & (v << flag)) {
                    ++mapCompletion;
                }
            }
        }

        chestsOpened = 0;

        for (i = 0; i < 64; ++i) {
            if (vs_main_stateFlags.chestsOpened[i] != 0) {
                ++chestsOpened;
            }
        }

        if (vs_main_scoredata.mapCompletion < mapCompletion) {
            vs_main_scoredata.mapCompletion = mapCompletion;
        }
        if (vs_main_scoredata.openedChestCount < chestsOpened) {
            vs_main_scoredata.openedChestCount = chestsOpened;
        }

        _mapCompletion = (mapCompletion * 100) / 361;

        _calculateScore();
        _determineRank();

        return 1;
    }

    return 0;
}

static int _newTimeSlot;
static int _timeTrialTime;
static u_short _clutBuf[160];

int _initTimeAttackEnd(void)
{
    static vs_main_DiscRead cdSlot;
    static void* timData;
    PC_SNAPSHOT_POINTERS(timData, 1);

    int i;
    int state = vs_battle_submenuState;

    if (state == 0) {

        vs_render_reserveTexturePages(0x1D, 1, 5);

        timData = VS_HEAP_BYTES_R(tim_file, _disFiles[timeDis].size);
        cdSlot = vs_main_allocateAssetFileSlot(&_disFiles[1]);

        vs_main_cdEnqueue(cdSlot, timData);

        ++vs_battle_submenuState;

    } else if (state == 1) {
        /* (the file is in: a read is in when it is queued; the step stays, as the original's poll) */
        TIM_IMAGE tim;

        vs_battle_parseTim(timData, &tim);

        if (tim.paddr != NULL) {
            _disWriteSheet(timeDis, 0, &tim);
        }

        if (tim.caddr != NULL) {
            tim.caddr[0] = 0;

            _disWritePalette(timeDis, &tim, 160);
            vs_main_memcpy(_clutBuf, tim.caddr, sizeof _clutBuf);
        }

        vs_main_freeCdQueueSlot(cdSlot);
        vs_menu_resultsQueueResultsMusic();

        ++vs_battle_submenuState;
    } else {
        vs_main_clearMusicLoadQueue(); /* (the music's reads: in when queued, no wait) */

        vs_audio_playMusicSlot(2, 0x7F, 0);

        _timeTrialTime = (vs_main_stateFlags.timeAttackMins << 0x10)
                       | (vs_main_stateFlags.timeAttackSecs << 8)
                       | vs_main_stateFlags.timeAttackHundredths;

        if (_timeTrialTime == 0) {
            _timeTrialTime = (59 << 16) | (59 << 8) | 99;
        }

        for (i = 0; i < 3; ++i) {
            int record;

            if ((vs_main_scoredata
                        .bossTimeTrialScores[vs_main_stateFlags.timeAttackBoss][i]
                        .time)
                < _timeTrialTime) {
                continue;
            }

            for (record = 2; i < record; --record) {
                vs_main_scoredata
                    .bossTimeTrialScores[vs_main_stateFlags.timeAttackBoss][record]
                    .time = vs_main_scoredata
                                .bossTimeTrialScores[vs_main_stateFlags.timeAttackBoss]
                                                    [record - 1]
                                .time;
                vs_main_scoredata
                    .bossTimeTrialScores[vs_main_stateFlags.timeAttackBoss][record]
                    .round = vs_main_scoredata
                                 .bossTimeTrialScores[vs_main_stateFlags.timeAttackBoss]
                                                     [record - 1]
                                 .round;
                vs_main_scoredata
                    .bossTimeTrialScores[vs_main_stateFlags.timeAttackBoss][record]
                    .difficulty =
                    vs_main_scoredata
                        .bossTimeTrialScores[vs_main_stateFlags.timeAttackBoss]
                                            [record - 1]
                        .difficulty;
            }

            vs_main_scoredata.bossTimeTrialScores[vs_main_stateFlags.timeAttackBoss][i]
                .time = _timeTrialTime;
            vs_main_scoredata.bossTimeTrialScores[vs_main_stateFlags.timeAttackBoss][i]
                .round = vs_main_stateFlags.clearCount;
            vs_main_scoredata.bossTimeTrialScores[vs_main_stateFlags.timeAttackBoss][i]
                .difficulty = vs_main_stateFlags.difficulty;

            break;
        }

        _newTimeSlot = i;
        _screenTimer = 0;
        _screenState = 0;
        _elementAnimationState = 0;
        vs_battle_submenuState = 0;

        vs_main_freeHeapR(timData);
        timData = NULL;

        return 1;
    }
    return 0;
}

int _initTimeAttackStart(void)
{
    static vs_main_DiscRead cdSlot;
    static void* timData;
    PC_SNAPSHOT_POINTERS(timData, 1);

    if (vs_battle_submenuState == 0) {

        vs_render_reserveTexturePages(0x1D, 2, 5);

        timData = VS_HEAP_BYTES_R(tim_file, _disFiles[attackDis].size);
        cdSlot = vs_main_allocateAssetFileSlot(&_disFiles[attackDis]);

        vs_main_cdEnqueue(cdSlot, timData);

        ++vs_battle_submenuState;
    } else if (vs_battle_submenuState == 1) {
        /* (the file is in: a read is in when it is queued; the step stays, as the original's poll) */
        int i;
        TIM_IMAGE tim;

        for (i = 0; i < 2; ++i) {
            vs_battle_parseTim(timData + i * 0x8220, &tim);

            if (tim.paddr != NULL) {
                _disWriteSheet(attackDis, i, &tim);
            }

            if (i == 0) {
                if (tim.caddr != NULL) {
                    tim.caddr[0] = 0;

                    _disWritePalette(attackDis, &tim, 160);
                }
            }
        }

        vs_main_freeCdQueueSlot(cdSlot);

        ++vs_battle_submenuState;
    } else {
        vs_main_freeHeapR(timData);
        timData = NULL;

        _onScreenMapCompletion = 0;
        _onScreenScore = 0;
        _screenTimer = 0;
        _screenState = 0;
        _elementAnimationState = 0;
        _buffReelSelection = 0;
        vs_battle_submenuState = 0;
        return 1;
    }

    return 0;
}

void vs_menu_resultsQueueResultsMusic(void)
{
    if ((vs_main_soundData.currentMusicId != 7)
        && (((vs_main_soundData.currentMusicId - 31) < 9) || ((vs_main_soundData.currentMusicId - 45) < 5))) {
        vs_main_loadMusicSlot(vs_main_soundData.currentMusicId + 100, 2);
    } else {
        vs_main_loadMusicSlot(128, 2);
    }
}

static int _renderCongratulationsScreen(void);
static int _renderTimeAttackStart(void);
static int _renderTimeAttackEnd(void);
static int _renderCubePuzzleStart(void);
static int _renderCubePuzzleEnd(void);
static int _renderCubePuzzleQuit(void);

int _execMenu(void)
{
    int ret;

    switch (vs_main_stateFlags.menuFSubmenu) {
    case 0:
        ret = _renderCongratulationsScreen();
        break;

    case 1:
        ret = _renderTimeAttackStart();
        break;

    case 2:
        ret = _renderTimeAttackEnd();
        break;

    case 3:
        ret = 1;
        break;

    case 4:
        ret = _renderCubePuzzleStart();
        break;

    case 5:
        ret = _renderCubePuzzleEnd();
        break;

    case 6:
        ret = _renderCubePuzzleQuit();
        break;
    }

    // BUG: potential garbage
    return ret;
}

enum disIndices {
    disIndexCommonZero,
    disIndexRank0Comma = 10,
    disIndexRank0Bonus,
    disIndexRank0RiskbreakerRank,
    disIndexRank0Str,
    disIndexRank0Agl,
    disIndexRank0Int,
    disIndexRank0Hp,
    disIndexRank0Mp,
    disIndexRank0Score,
    disIndexRank0Percent,
    disIndexRank0Pts,
    disIndexRank0MapCompleted,
    disIndexRank0Congratulations,
    disIndexRank0Plus = 24,
    disIndexRank0Minus,
    disIndexRank0Colon,
    disIndexRank1Grand,
    disIndexRank1Master,
    disIndexRank1Breaker,
    disIndexRank1Paladin,
    disIndexRank1Gladiator,
    disIndexRank1Raging,
    disIndexRank1Berserker,
    disIndexRank1Radiant,
    disIndexRank1Couragous,
    disIndexRank1Adventurer,
    disIndexRank1Knight,
    disIndexRank1Archer = 39,
    disIndexRank1DareDevil = 42,
    disIndexRank1Blade = 44,
    disIndexRank2Of = 48,
    disIndexRank2Mystic = 55,
    disIndexRank2Wanderer,
    disIndexRank2Destroyer,
    disIndexRank2Gladiator,
    disIndexRank2Spectrebane,
    disIndexRank2Normal,
    disIndexRank2Phantom,
    disIndexRank2Fighter,
    disIndexRank2Demon,
    disIndexRank2Eater,
    disIndexRank2Agent,
    disIndexRank2Dragon,
    disIndexRank2Slayer,
    disIndexRank2Cartographer,
    disIndexTime0NewRecord = 69,
    disIndexTime0TimeAttackResults,
    disIndexTime0Time = 72,
    disIndexTime0Prime,
    disIndexTime0DoublePrime,
    disIndexTime0First,
    disIndexTime0Excellent = 78,
    disIndexTime0Dash = 83,
    disIndexAttack0Course,
    disIndexAttack0Minotaur,
    disIndexAttack0Death = 91,
    disIndexAttack0OgreZombie = 93,
    disIndexAttack0BestTime = 95,
    disIndexAttack0Three,
    disIndexAttack0TimeAttack = 100,
    disIndexIq0EvolveOrDie = 102,
    disIndexIq0AverageTime = 104,
    disIndexIq0Foodchain = 105,
    disIndexIq1GameDesigner = 107,
    disIndexEsc0GivingUp = 123,
    disIndexEsc0Chicken = 125,
};

/* A texture of the .DIS files' sheets: its texels (x, y, w, h) in its sheet (the file's page `sheet`, an image of its own), and the colour its
 * CLUT starts at in the file's palette. */
typedef struct {
    char x;
    char y;
    char w;
    char h;
    u_char sheet;
    u_char colour;
} _disTexture_t;

static _disTexture_t _disMap[] = {
    { 0, 0, 14, 20, 0, 0 },
    { 14, 0, 14, 20, 0, 0 },
    { 28, 0, 14, 20, 0, 0 },
    { 42, 0, 14, 20, 0, 0 },
    { 56, 0, 14, 20, 0, 0 },
    { 70, 0, 14, 20, 0, 0 },
    { 84, 0, 14, 20, 0, 0 },
    { 98, 0, 14, 20, 0, 0 },
    { 112, 0, 14, 20, 0, 0 },
    { 126, 0, 14, 20, 0, 0 },
    { 240, 16, 4, 8, 0, 0 },
    { 148, 4, 60, 16, 0, 0 },
    { 6, 24, 154, 16, 0, 0 },
    { 4, 44, 38, 18, 0, 0 },
    { 50, 44, 44, 18, 0, 0 },
    { 98, 44, 38, 18, 0, 0 },
    { 144, 44, 30, 18, 0, 0 },
    { 182, 44, 34, 18, 0, 0 },
    { 0, 64, 66, 22, 0, 0 },
    { 104, 70, 12, 12, 0, 0 },
    { 118, 70, 28, 14, 0, 0 },
    { 0, 88, 170, 22, 0, 0 },
    { 8, 118, 136, 24, 0, 0 },
    { 8, 150, 134, 24, 0, 0 },
    { 200, 82, 10, 10, 0, 0 },
    { 216, 82, 8, 6, 0, 0 },
    { 232, 82, 6, 12, 0, 0 },
    { 30, 12, 66, 24, 1, 0 },
    { 98, 12, 70, 24, 1, 0 },
    { 170, 12, 76, 24, 1, 0 },
    { 70, 36, 72, 24, 1, 0 },
    { 144, 36, 102, 24, 1, 0 },
    { 78, 60, 70, 24, 1, 0 },
    { 152, 60, 94, 24, 1, 0 },
    { 38, 84, 80, 24, 1, 0 },
    { 118, 84, 122, 24, 1, 0 },
    { 46, 108, 118, 24, 1, 0 },
    { 166, 108, 74, 24, 1, 0 },
    { 78, 132, 94, 24, 1, 0 },
    { 172, 132, 74, 24, 1, 0 },
    { 82, 156, 86, 24, 1, 0 },
    { 170, 156, 76, 24, 1, 0 },
    { 60, 180, 96, 24, 1, 0 },
    { 158, 180, 88, 24, 1, 0 },
    { 120, 204, 54, 24, 1, 0 },
    { 178, 204, 68, 24, 1, 0 },
    { 56, 228, 114, 24, 1, 0 },
    { 172, 228, 72, 24, 1, 0 },
    { 110, 12, 26, 24, 2, 0 },
    { 138, 12, 54, 24, 2, 0 },
    { 194, 12, 52, 24, 2, 0 },
    { 64, 36, 88, 24, 2, 0 },
    { 182, 36, 64, 24, 2, 0 },
    { 90, 60, 90, 24, 2, 0 },
    { 184, 60, 62, 24, 2, 0 },
    { 82, 84, 66, 24, 2, 0 },
    { 148, 84, 98, 24, 2, 0 },
    { 42, 108, 102, 24, 2, 0 },
    { 144, 108, 102, 24, 2, 0 },
    { 50, 132, 116, 24, 2, 0 },
    { 168, 132, 78, 24, 2, 0 },
    { 74, 156, 92, 24, 2, 0 },
    { 166, 156, 80, 24, 2, 0 },
    { 58, 180, 68, 24, 2, 0 },
    { 130, 180, 52, 24, 2, 0 },
    { 184, 180, 62, 24, 2, 0 },
    { 106, 204, 78, 24, 2, 0 },
    { 188, 204, 58, 24, 2, 0 },
    { 106, 228, 140, 24, 2, 0 },
    { 146, 2, 88, 14, 0, 128 },
    { 0, 24, 144, 24, 0, 96 },
    { 0, 48, 144, 24, 0, 96 },
    { 176, 78, 56, 18, 0, 32 },
    { 144, 16, 8, 8, 0, 32 },
    { 152, 16, 8, 8, 0, 32 },
    { 192, 18, 32, 20, 0, 32 },
    { 180, 38, 44, 20, 0, 32 },
    { 184, 58, 40, 20, 0, 32 },
    { 2, 72, 116, 20, 0, 64 },
    { 0, 96, 70, 20, 0, 64 },
    { 72, 96, 68, 20, 0, 64 },
    { 122, 72, 46, 20, 0, 64 },
    { 144, 96, 100, 20, 0, 64 },
    { 238, 4, 12, 16, 0, 0 },
    { 166, 20, 76, 18, 0, 64 },
    { 4, 32, 140, 24, 0, 128 },
    { 4, 56, 114, 24, 0, 128 },
    { 4, 80, 204, 24, 0, 128 },
    { 4, 104, 198, 24, 0, 128 },
    { 4, 128, 232, 24, 0, 128 },
    { 4, 152, 204, 24, 0, 128 },
    { 4, 176, 114, 24, 0, 128 },
    { 122, 56, 100, 24, 0, 128 },
    { 4, 200, 176, 24, 0, 128 },
    { 4, 227, 212, 28, 0, 96 },
    { 146, 180, 100, 18, 0, 32 },
    { 158, 14, 86, 106, 1, 0 },
    { 50, 14, 92, 106, 1, 0 },
    { 16, 14, 30, 106, 1, 0 },
    { 30, 132, 204, 106, 1, 0 },
    { 4, 227, 106, 28, 0, 0 },
    { 110, 227, 106, 28, 0, 0 },
    { 4, 120, 111, 30, 0, 0 },
    { 115, 120, 111, 30, 0, 0 },
    { 4, 150, 160, 24, 0, 0 },
    { 8, 176, 170, 24, 0, 0 },
    { 8, 200, 116, 24, 0, 0 },
    { 8, 8, 170, 20, 1, 128 },
    { 8, 28, 134, 20, 1, 128 },
    { 102, 48, 118, 20, 1, 128 },
    { 8, 48, 94, 20, 1, 128 },
    { 142, 28, 88, 20, 1, 128 },
    { 8, 68, 142, 20, 1, 128 },
    { 8, 88, 144, 20, 1, 128 },
    { 8, 108, 128, 20, 1, 128 },
    { 8, 128, 98, 20, 1, 128 },
    { 136, 108, 104, 20, 1, 128 },
    { 8, 148, 156, 20, 1, 128 },
    { 8, 168, 174, 20, 1, 128 },
    { 106, 128, 88, 20, 1, 128 },
    { 8, 188, 154, 20, 1, 128 },
    { 8, 208, 156, 20, 1, 128 },
    { 8, 228, 194, 20, 1, 128 },
    { 0, 0, 160, 24, 0, 96 },
    { 0, 24, 160, 24, 0, 96 },
    { 0, 48, 160, 24, 0, 64 },
    { 0, 72, 160, 24, 0, 64 },
};

/* The images of the .DIS files (their pages and palette rows: pc/src/images.h), by file, and the file loaded last (each screen's
 * _initMenu loads its own). The name tables are host memory, out of the overlay's saved statics. */
static char const* const _disSheetNames[][3] __attribute__((section(".data.rood_host_names"))) = {
    [rankDis] = { "end_screen.congratulations.0", "end_screen.congratulations.1", "end_screen.congratulations.2" },
    [timeDis] = { "end_screen.time_attack_end.0" },
    [attackDis] = { "end_screen.time_attack_start.0", "end_screen.time_attack_start.1" },
    [iqDis] = { "end_screen.cube_puzzle_start.0", "end_screen.cube_puzzle_start.1" },
    [escDis] = { "end_screen.cube_puzzle_quit.0" },
};
static char const* const _disPaletteNames[] __attribute__((section(".data.rood_host_names"))) = {
    [rankDis] = "end_screen.congratulations_palette",
    [timeDis] = "end_screen.time_attack_end_palette",
    [attackDis] = "end_screen.time_attack_start_palette",
    [iqDis] = "end_screen.cube_puzzle_start_palette",
    [escDis] = "end_screen.cube_puzzle_quit_palette",
};
static int _disLoaded;

/* The loaded file's sheet `sheet`. A texture of a page the file has not (a texture of another file's) names the first file's page there: the
 * same place, so it draws what the game drew (what that place holds). */
static pc_image _disSheet(int sheet)
{
    char const* name = _disSheetNames[_disLoaded][sheet];
    return pc_image_named(name != NULL ? name : _disSheetNames[rankDis][sheet]);
}
static pc_image _disPalette(void) { return pc_image_named(_disPaletteNames[_disLoaded]); }
/* A texture's page word with the blend mode, and its palette word `step` CLUTs on (renderTextures.h). */
#define _disPage(id, blend) pc_image_page_word(_disSheet(_disMap[id].sheet), (blend))
#define _disClut(id, step) pc_image_palette_word(_disPalette(), _disMap[id].colour + (step) * 16, 0)
/* A loaded file's page `sheet` (its first 255 rows: the game's own height) and its palette row, `colours` long. */
static void _disWriteSheet(int file, int sheet, TIM_IMAGE* tim)
{
    _disLoaded = file;
    pc_image_write(pc_image_create(_disSheetNames[file][sheet], tim->prect->w, 255), 0, 0, tim->prect->w, 255, tim->paddr);
}
static void _disWritePalette(int file, TIM_IMAGE* tim, int colours)
{
    _disLoaded = file;
    pc_image_write(pc_image_create(_disPaletteNames[file], colours, 1), 0, 0, colours, 1, tim->caddr);
}
/* The loaded file's images given up with the pages the game reserved for them. */
static void _disRelease(void)
{
    int sheet;

    for (sheet = 0; sheet < 3; ++sheet) {
        if (_disSheetNames[_disLoaded][sheet] != NULL) {
            pc_image_release_named(_disSheetNames[_disLoaded][sheet]);
        }
    }
    pc_image_release_named(_disPaletteNames[_disLoaded]);
}
/* The palette word of the CLUT `colour` colours into the loaded file's palette. */
static u_short _disColours(int colour) { return pc_image_palette_word(_disPalette(), colour, 0); }

/**
 * First element == word count, followed by indices into pages 1 and 2 of RANK.DIS
 */
static u_char _riskbreakerRanks[][4] = { { 3, disIndexRank1Grand, disIndexRank1Master,
                                             disIndexRank1Breaker },
    { 2, disIndexRank1Grand, disIndexRank1Paladin },
    { 2, disIndexRank1Radiant, disIndexRank1Knight },
    { 2, disIndexRank1Raging, disIndexRank1Berserker },
    { 2, disIndexRank2Dragon, disIndexRank2Slayer },
    { 2, disIndexRank1Couragous, disIndexRank1Adventurer },
    { 2, disIndexRank1Master, disIndexRank1Gladiator },
    { 2, disIndexRank1Blade, disIndexRank1Master },
    { 2, disIndexRank2Mystic, disIndexRank2Wanderer }, { 1, disIndexRank1Paladin },
    { 1, disIndexRank2Spectrebane }, { 1, disIndexRank2Destroyer },
    { 1, disIndexRank1Berserker }, { 1, disIndexRank1DareDevil },
    { 1, disIndexRank1Gladiator }, { 2, disIndexRank2Normal, disIndexRank2Agent } };

enum BuffReelStats {
    buffReelStatStr = 13,
    buffReelStatAgi,
    buffReelStatInt,
    buffReelStatHp,
    buffReelStatMp
};

static _buffReels_t _buffReels[][16] = {
    { { buffReelStatHp, 5 }, { buffReelStatHp, 3 }, { buffReelStatStr, 2 },
        { buffReelStatAgi, 1 }, { buffReelStatHp, 4 }, { buffReelStatInt, 1 },
        { buffReelStatMp, 2 }, { buffReelStatHp, 3 }, { buffReelStatStr, 2 },
        { buffReelStatMp, 1 }, { buffReelStatHp, 4 }, { buffReelStatHp, 4 },
        { buffReelStatStr, 3 }, { buffReelStatHp, 3 }, { buffReelStatMp, 2 },
        { buffReelStatStr, 1 } },
    { { buffReelStatMp, 1 }, { buffReelStatHp, 4 }, { buffReelStatInt, 1 },
        { buffReelStatHp, 3 }, { buffReelStatHp, 5 }, { buffReelStatHp, 4 },
        { buffReelStatInt, 2 }, { buffReelStatStr, 1 }, { buffReelStatHp, 4 },
        { buffReelStatMp, 2 }, { buffReelStatAgi, 1 }, { buffReelStatInt, 3 },
        { buffReelStatHp, 4 }, { buffReelStatInt, 2 }, { buffReelStatHp, 3 },
        { buffReelStatHp, 3 } },
    { { buffReelStatHp, 4 }, { buffReelStatInt, 1 }, { buffReelStatAgi, 2 },
        { buffReelStatHp, 4 }, { buffReelStatMp, 2 }, { buffReelStatAgi, 1 },
        { buffReelStatMp, 1 }, { buffReelStatHp, 3 }, { buffReelStatAgi, 3 },
        { buffReelStatHp, 4 }, { buffReelStatHp, 3 }, { buffReelStatHp, 5 },
        { buffReelStatAgi, 2 }, { buffReelStatMp, 2 }, { buffReelStatHp, 3 },
        { buffReelStatStr, 1 } }
};

static void _renderCongratulations(int arg0, int arg1, int arg2);
static void _renderIncrementalScore(int arg0, int arg1, int arg2, int arg3);
static void _renderIncrementalMapCompletion(int arg0, int arg1, int arg2, int arg3);
static void _renderRiskbreakerRankHeader(int arg0, int arg1, int arg2);
static void _renderRiskbreakerRank(int arg0, int arg1, int arg2);
void _renderStatWheel(int, int, int, int);
static void _renderPressButtonPrompt(int, int, int, int);
static void _renderScore(int arg0, int arg1, int arg2, int arg3);
static void _renderMapCompletion(int arg0, int arg1, int arg2, int arg3);
static void _raiseMaxStrength(int amount);
static void _raiseMaxIntelligence(int amount);
static void _raiseMaxAgility(int amount);
static void _raiseMaxHP(int amount);
static void _raiseMaxMP(int amount);

static int _incrementingScore;
static int _incrementingMapCompletion;

#ifdef ROOD_PC
/* PC_CLASSIC (classic_hook.h): the frame's calls to the drawing leaves, in the order made, each as it was called
 * (before its own tests), with the _disMap entry it names (pc_classic_menuf; read by rood.classic's menuf). */
static pc_classic_menuf _pcMenuF;
static int _pcMenuFOn;
static pc_view_layer _pcMenuFLayer;
static void _pcMenuFCall(int op, int x, int y, int tex, int a, int b, P_CODE* colours)
{
    pc_classic_menuf_call* c;
    if (!_pcMenuFOn || _pcMenuF.count < 0)
        return;
    if (_pcMenuF.count >= PC_CLASSIC_MENUF_CALLS) {
        _pcMenuF.count = -1; /* (more than the record holds: the game draws the frame) */
        return;
    }
    c = &_pcMenuF.call[_pcMenuF.count++];
    memset(c, 0, sizeof *c);
    c->op = op;
    c->layer = (unsigned char)_pcMenuFLayer;
    c->tex = tex < 0 ? 0xFF : tex;
    if (tex >= 0) {
        c->u = _disMap[tex].x;
        c->v = _disMap[tex].y;
        c->w = _disMap[tex].w;
        c->h = _disMap[tex].h;
        c->tpage = _disPage(tex, 0);
        c->clut = _disClut(tex, 0);
    }
    c->x = x;
    c->y = y;
    c->a = a;
    c->b = b;
    if (colours != NULL) {
        memcpy(&c->colour[0], &colours[0], 4);
        memcpy(&c->colour[1], &colours[1], 4);
    }
}
#define PC_MENUF_CALL(op, x, y, tex, a, b, colours) \
    _pcMenuFCall(PC_CLASSIC_MENUF_##op, x, y, tex, a, b, colours)
#define PC_MENUF_PROMPT(first, second) \
    (strncpy((char*)_pcMenuF.prompt[0], first, 7), strncpy((char*)_pcMenuF.prompt[1], second, 7))
/* A call and the items it emits use the same viewport layer. */
#define PC_MENUF_LAYER(layer, ...) \
    do { \
        pc_view_layer previous_layer = _pcMenuFLayer; \
        _pcMenuFLayer = (layer); \
        int first_item = pc_frame_count(); \
        __VA_ARGS__; \
        pc_frame_view_layer(first_item, _pcMenuFLayer); \
        _pcMenuFLayer = previous_layer; \
    } while (0)
#else
#define PC_MENUF_CALL(op, x, y, tex, a, b, colours)
#define PC_MENUF_PROMPT(first, second)
#define PC_MENUF_LAYER(layer, ...) __VA_ARGS__
#endif

int _renderCongratulationsScreen(void)
{
    static int _stateTimer;
#ifdef ROOD_PC
    /* The screen's pictures of words named with their words, for the font to set them (pc/src/ui_traced.h: host memory, only what is
     * drawn changes; lower case: small capitals). The pictures a line lays out by their letters give their letters' rows and columns in
     * their boxes (top, bottom, left, right: the sheet's lettering, the size the font sets them at). */
    static const struct {
        u_char index;
        const char* text;
        short body[4];
    } words[] = { /* (leading marks, ui_traced.c: '<' set left, '>' set right, '#' a figure, '^' a sign at the figures' size, '_' a
                   * comma) */
        { 0, "#0" }, { 1, "#1" }, { 2, "#2" }, { 3, "#3" }, { 4, "#4" }, { 5, "#5" }, { 6, "#6" }, { 7, "#7" }, { 8, "#8" },
        { 9, "#9" }, { disIndexRank0Comma, "_," }, { disIndexRank0Bonus, ">BONUS", { 1, 13, 2, 58 } },
        { disIndexRank0RiskbreakerRank, "Riskbreaker Rank" }, { disIndexRank0Str, "STR", { 2, 14, 4, 36 } },
        { disIndexRank0Agl, "AGL", { 2, 15, 2, 40 } }, { disIndexRank0Int, "INT", { 2, 14, 3, 35 } },
        { disIndexRank0Hp, "HP", { 2, 14, 4, 28 } }, { disIndexRank0Mp, "MP", { 2, 14, 3, 31 } },
        { disIndexRank0Score, ">Score", { 5, 20, 2, 63 } }, { disIndexRank0Percent, "<%", { 2, 11, 1, 10 } },
        { disIndexRank0Pts, "<pts.", { 2, 11, 3, 27 } }, { disIndexRank0MapCompleted, ">Map Completed", { 5, 20, 1, 168 } },
        { disIndexRank0Congratulations, ">CONGRAT" }, { disIndexRank0Congratulations + 1, "<ULATIONS" },
        { disIndexRank0Plus, "^+" }, { disIndexRank0Minus, "^-" }, { disIndexRank0Colon, "<:", { 3, 10, 1, 3 } },
        { disIndexRank1Grand, "GRAND" }, { disIndexRank1Master, "MASTER" }, { disIndexRank1Breaker, "BREAKER" },
        { disIndexRank1Paladin, "PALADIN" }, { disIndexRank1Gladiator, "GLADIATOR" }, { disIndexRank1Raging, "RAGING" },
        { disIndexRank1Berserker, "BERSERKER" }, { disIndexRank1Radiant, "RADIANT" },
        { disIndexRank1Couragous, "COURAGEOUS" }, { disIndexRank1Adventurer, "ADVENTURER" },
        { disIndexRank1Knight, "KNIGHT" }, { disIndexRank1DareDevil, "DAREDEVIL" }, { disIndexRank1Blade, "BLADE" },
        { disIndexRank2Mystic, "MYSTIC" }, { disIndexRank2Wanderer, "WANDERER" }, { disIndexRank2Destroyer, "DESTROYER" },
        { disIndexRank2Spectrebane, "SPECTREBANE" }, { disIndexRank2Normal, "NORMAL" }, { disIndexRank2Agent, "AGENT" },
        { disIndexRank2Dragon, "DRAGON" }, { disIndexRank2Slayer, "SLAYER" } };
    pc_ui_traced_plain_palette(_disColours(48)); /* (the stat wheel's faded rows: added, then subtracted) */
    for (u_int i = 0; i < sizeof words / sizeof *words; ++i) {
        const _disTexture_t* t = &_disMap[words[i].index];
        pc_ui_traced_text(words[i].index, _disPage(words[i].index, 0), _disClut(words[i].index, 0), (u_char)t->x, (u_char)t->y,
            (u_char)t->w, (u_char)t->h, words[i].text, words[i].body[1] ? words[i].body : NULL);
    }
#endif

    if (_screenState != 3) {
        if (_screenTimer == 208) {
            vs_main_playSfxDefault(0x7E, 0x77);
            vs_main_playSfxDefault(0x7E, 0x78);
        }

        _renderCongratulations(160, 40, _screenTimer);
        _renderIncrementalScore(160, 80, _screenTimer - 32, _screenState);
        _renderIncrementalMapCompletion(160, 102, _screenTimer - 112, _screenState);
        _renderRiskbreakerRankHeader(160, 138, _screenTimer - 192);
        _renderRiskbreakerRank(160, 154, _screenTimer - 208);
        _renderStatWheel(130, 190, _screenTimer - 272, _screenState);
    }

#ifdef VS_SELECTABLE_ROULETTE
    /* The bonus wheel doesn't spin: Down/Up move it one entry, Circle takes the bonus shown */
    if ((_screenState == 0) && ((_screenTimer - 272) > 0)) {
        static signed char _reelStep; /* pixels left to scroll (an entry is 16) */

        if (_reelStep > 0) {
            _buffReelSelection = (_buffReelSelection + 4) & 0xFF;
            _reelStep -= 4;
        } else if (_reelStep < 0) {
            _buffReelSelection = (_buffReelSelection - 4) & 0xFF;
            _reelStep += 4;
        }
        if (_elementAnimationState < 48) {
            if (_screenTimer > 288) {
                ++_elementAnimationState;
                _renderPressButtonPrompt(214, 187, _elementAnimationState, _screenTimer);
            }
        } else {
            if (_reelStep == 0) {
                if (vs_main_buttonsPressed.all & PAD_DOWN) {
                    _reelStep = -16; /* the next entry below comes up into the window */
                } else if (vs_main_buttonsPressed.all & PAD_UP) {
                    _reelStep = 16;
                } else if (vs_main_buttonsPressed.all & PAD_CIRCLE) {
                    vs_main_playSfxDefault(0x7E, 0x77);
                    vs_main_playSfxDefault(0x7E, 0x78);
                    _screenState = 2;
                    _stateTimer = 0;
                }
            }
            _renderPressButtonPrompt(214, 187, 48, _screenTimer);
        }
    } else
#endif
    if (_screenState == 0) {
        _buffReelSelection = (_buffReelSelection + (_elementAnimationState >> 3)) & 0xFF;
        if ((_screenTimer - 272) > 0) {

            if (_elementAnimationState == 8) {
                vs_main_playSfxDefault(0x7E, 0x74);
                vs_main_playSfxDefault(0x7E, 0x75);
            }

            if (_elementAnimationState < 48) {
                if (_screenTimer > 288) {
                    ++_elementAnimationState;

                    _renderPressButtonPrompt(
                        214, 187, _elementAnimationState, _screenTimer);
                }
            } else {
                if ((vs_main_buttonsPressed.all & PAD_CIRCLE) || _screenTimer > 2072) {

                    if (vs_main_buttonsPressed.all & PAD_CIRCLE) {
                        vs_main_playSfxDefault(0x7E, 0x76);
                    }

                    _screenState = 1;
                    _stateTimer = 0;

                    vs_audio_fadeSfxVolume(0x7E, 0x74, 0x40, 0x30);
                    vs_audio_fadeSfxVolume(0x7E, 0x75, 0x40, 0x30);
                    vs_audio_fadeSfxPitch(0x7E, 0x74, -0x10, 0x30);
                    vs_audio_fadeSfxPitch(0x7E, 0x75, -0x10, 0x30);
                }

                _renderPressButtonPrompt(214, 187, 48, _screenTimer);
            }
        } else if (vs_main_buttonsPressed.all & PAD_CIRCLE) {

            vs_audio_stopSfx(0x7E, 0);

            _screenTimer = 272;
            _incrementingScore = 0;
            _incrementingMapCompletion = 0;
            _onScreenMapCompletion = _mapCompletion;
            _onScreenScore = _score;
        }
    } else if (_screenState == 1) {
        int temp_v1;
        int temp_a2_2 = 48 - _stateTimer;

        if (temp_a2_2 > 0) {
            _renderPressButtonPrompt(0xD6, 0xBB, temp_a2_2, _screenTimer);
        }

        temp_v1 = _buffReelSelection + (_elementAnimationState >> 3);
        _buffReelSelection = temp_v1 & 0xFF;

        if (_elementAnimationState >= 9) {
            --_elementAnimationState;
        }

        temp_v1 &= 0xF;

        if ((temp_v1 == 8) && (_elementAnimationState == temp_v1)) {

            vs_audio_stopSfx(0x7E, 0x74);
            vs_audio_stopSfx(0x7E, 0x75);
            vs_main_playSfxDefault(0x7E, 0x77);
            vs_main_playSfxDefault(0x7E, 0x78);

            _screenState = 2;
            _stateTimer = 0;
        }
    } else if (_screenState == 2) {
        if ((vs_main_buttonsPressed.all & PAD_CIRCLE) || (_stateTimer > 450)) {
            _screenState = 3;
            _stateTimer = 0;
        }
    } else {

        _renderCongratulations(160, 40, 8 - _stateTimer);
        _renderScore(160, 80, 8 - _stateTimer, 3);
        _renderMapCompletion(160, 102, 8 - _stateTimer, 3);
        _renderRiskbreakerRankHeader(160, 138, 8 - _stateTimer);
        _renderRiskbreakerRank(160, 154, 8 - _stateTimer);
        _renderStatWheel(130, 190, 8 - _stateTimer, 3);

        if (_stateTimer >= 8) {
            int amount = _buffReels[_buffReelIndex][(char)_buffReelSelection / 16].amount;
            switch ((short)(_buffReels[_buffReelIndex][(char)_buffReelSelection / 16].stat
                            - 13)) {
            case 0:
                _raiseMaxStrength(amount);
                break;

            case 1:
                _raiseMaxAgility(amount);
                break;

            case 2:
                _raiseMaxIntelligence(amount);
                break;

            case 3:
                _raiseMaxHP(amount);
                break;

            case 4:
                _raiseMaxMP(amount);
                break;
            }

            vs_render_retireTexturePages(0x1D, 3, 5);
            _disRelease();
            _nop2();

            return 1;
        }
    }

    ++_stateTimer;
    ++_screenTimer;
    return 0;
}

static void _pulseTimeAttackEnd(int);
static void _renderTimeAttackResultsHeader(int arg0, int arg1, int arg2);
static void _renderHeaderAndIncrementalTime(int, int, int);
static void _renderTimeAttackRatingWipe(int arg0, int arg1, int arg2);
static void _renderNewRecord(int arg0, int arg1, int arg2);
static void _renderStoredTime(int arg0, int arg1, int arg2, int arg3);
static void _renderHeaderAndTime(int, int, int);
static void _renderTimeAttackRating(int arg0, int arg1, int arg2);
static void _renderAllStoredTimes(int arg0, int arg1, int arg2);

int _renderTimeAttackEnd(void)
{
    int var_v0 = vs_core_mathSineQ12(_elementAnimationState);

    _pulseTimeAttackEnd(ABS(var_v0) / 256);

    _elementAnimationState = (_elementAnimationState + 64) & 0xFFF;

    if (_screenState == 0) {
        if (_screenTimer == 0x30) {
            vs_main_playSfxDefault(0x7E, 0x72);
        }

        if (_screenTimer == 0x60) {
            vs_audio_stopSfx(0x7E, 0x72);
            vs_main_playSfxDefault(0x7E, 0x73);
        }

        _renderTimeAttackResultsHeader(160, 52, _screenTimer);
        PC_MENUF_LAYER(PC_LAYER_MENU_LEFT, _renderHeaderAndIncrementalTime(16, 164, _screenTimer - 32));
        PC_MENUF_LAYER(PC_LAYER_MENU_LEFT, _renderTimeAttackRatingWipe(16, 144, _screenTimer - 96));

        if (_newTimeSlot == 0) {
            PC_MENUF_LAYER(PC_LAYER_MENU_LEFT, _renderNewRecord(70, 184, _screenTimer - 128));
        }

        if ((_screenTimer == 128) && (_newTimeSlot == 0)) {
            vs_main_playSfxDefault(0x7E, 0x76);
        }

        if (_screenTimer == 160) {
            vs_main_playSfxDefault(0x7E, 0x73);
        }

        if (_screenTimer == 168) {
            vs_main_playSfxDefault(0x7E, 0x73);
        }

        if (_screenTimer == 176) {
            vs_main_playSfxDefault(0x7E, 0x73);
        }

        PC_MENUF_LAYER(PC_LAYER_MENU_RIGHT, _renderStoredTime(304, 144, 0, _screenTimer - 160));
        PC_MENUF_LAYER(PC_LAYER_MENU_RIGHT, _renderStoredTime(304, 144, 1, _screenTimer - 168));
        PC_MENUF_LAYER(PC_LAYER_MENU_RIGHT, _renderStoredTime(304, 144, 2, _screenTimer - 176));

        ++_screenTimer;

        if ((vs_main_buttonsPressed.all & PAD_CIRCLE) || (_screenTimer >= 192)) {

            vs_audio_stopSfx(0x7E, 0);

            _screenTimer = 0;
            ++_screenState;
        }
    } else if (_screenState == 1) {

        _renderTimeAttackResultsHeader(160, 52, 64);
        PC_MENUF_LAYER(PC_LAYER_MENU_LEFT, _renderHeaderAndTime(16, 164, 64));
        PC_MENUF_LAYER(PC_LAYER_MENU_LEFT, _renderTimeAttackRating(16, 144, 64));

        if (_newTimeSlot == 0) {
            PC_MENUF_LAYER(PC_LAYER_MENU_LEFT, _renderNewRecord(70, 184, 64));
        }

        PC_MENUF_LAYER(PC_LAYER_MENU_RIGHT, _renderAllStoredTimes(304, 144, 64));

        ++_screenTimer;

        if ((vs_main_buttonsPressed.all & PAD_CIRCLE) || (_screenTimer >= 450)) {

            if (vs_main_buttonsPressed.all & PAD_CIRCLE) {
                vs_main_playSfxDefault(0x7E, 5);
            }

            ++_screenState;
            _screenTimer = 7;
        }
    } else if (_screenState == 2) {

        _renderTimeAttackResultsHeader(160, 52, _screenTimer);
        PC_MENUF_LAYER(PC_LAYER_MENU_LEFT, _renderHeaderAndTime(16, 164, _screenTimer));
        PC_MENUF_LAYER(PC_LAYER_MENU_LEFT, _renderTimeAttackRating(16, 144, _screenTimer));

        if (_newTimeSlot == 0) {
            PC_MENUF_LAYER(PC_LAYER_MENU_LEFT, _renderNewRecord(70, 184, _screenTimer));
        }

        PC_MENUF_LAYER(PC_LAYER_MENU_RIGHT, _renderAllStoredTimes(304, 144, _screenTimer));

        if (_screenTimer > 0) {
            --_screenTimer;
        } else {
            ++_screenState;
        }
    } else {
        vs_render_retireTexturePages(29, 1, 5);
        _disRelease();

        return 1;
    }
    return 0;
}

static void _renderTimeAttackHeader(int x, int y, int timer);
static void _renderCourse(int arg0, int arg1, int arg2);
static void _renderBossName(int arg0, int arg1, int arg2);
static void _renderBestTimeHeader(int arg0, int arg1, int arg2);
static void _renderStartCountdown(int arg0, int arg1, int arg2);

int _renderTimeAttackStart(void)
{
    static int countdownOffsets[] = { 121, 93, 67, 43, 25, 12, 3, 0 };
    static vs_render_FramebufferEffectTranslation vs_menu_resultsCountdownScale[3] = { { 0x1029, 0x1029, 0x1000 },
        { 0x107A, 0x107A, 0x1000 } };
    static P_CODE colors[] = { { 220, 80, 64 }, { 64, 128, 220 }, { 128, 128, 128 } };

    int temp_v1_2;
    int x;

    if (_screenState == 0) {
        if ((_screenTimer == ((_screenTimer / 15) * 0xF)) && (_screenTimer < 0x2E)) {
            vs_main_playSfxDefault(0x7E, 0x7A);
            vs_main_playSfxDefault(0x7E, 0x7B);
            vs_main_playSfxDefault(0x7E, 0x7C);
        }

        _renderTimeAttackHeader(160, 48, _screenTimer);
        _renderCourse(160, 92, _screenTimer - 15);
        _renderBossName(160, 120, _screenTimer - 30);
        _renderBestTimeHeader(160, 156, _screenTimer - 45);

        ++_screenTimer;

        if (vs_main_buttonsPressed.all & PAD_CIRCLE) {
            _screenState = 2;
            _screenTimer = 0;
        } else if (_screenTimer >= 90) {
            _screenState = 1;
            _screenTimer = 8;
        }
    } else if (_screenState == 1) {
        --_screenTimer;

        _renderTimeAttackHeader(160, 48, _screenTimer);
        _renderCourse(160, 92, _screenTimer);
        _renderBossName(160, 120, _screenTimer);
        _renderBestTimeHeader(160, 156, _screenTimer);

        if ((vs_main_buttonsPressed.all & PAD_CIRCLE) || (_screenTimer == 0)) {
            _screenState = 2;
            _screenTimer = 0;
        }

    } else if (_screenState == 2) {
        vs_state_selectTickSpeed(4);
        vs_render_setFramebufferEffectRoll(0);
        vs_render_setFramebufferEffectScale(&vs_menu_resultsCountdownScale[0]);
        vs_render_setFramebufferEffectTint(&colors[1]);
        vs_render_setFramebufferEffectOffset((vs_render_FramebufferEffectTranslation*)(vs_menu_resultsCountdownScale + 2));
        vs_render_setFramebufferEffectBlendMode(0);
        vs_render_setFramebufferEffectDepth(0U);
        vs_render_setFramebufferEffectPreviousFrame(0);
        vs_render_setFramebufferEffectEnabled(1);

        ++_screenState;

    } else if (_screenState == 3) {

        temp_v1_2 = _screenTimer / 15;

        if (_screenTimer == (temp_v1_2 * 0xF)) {

            switch (temp_v1_2) {
            case 0:
            case 1:
            case 2:
                vs_main_playSfxDefault(0x7E, 0x7D);
                vs_main_playSfxDefault(0x7E, 0x7E);
                vs_main_playSfxDefault(0x7E, 0x7F);
                break;

            case 3:
                vs_main_playSfxDefault(0x7E, 0x80);
                vs_main_playSfxDefault(0x7E, 0x81);
                vs_main_playSfxDefault(0x7E, 0x82);
                break;
            }
        }

        if (_screenTimer >= 45) {

            if (_screenTimer == 45) {
                vs_render_setFramebufferEffectBlendMode(1);
                vs_render_setFramebufferEffectScale(&vs_menu_resultsCountdownScale[1]);
                vs_render_setFramebufferEffectTint(&colors[0]);
            } else if (_screenTimer == 0x2E) {
                vs_render_setFramebufferEffectBlendMode(0);
            } else if (_screenTimer == 0x37) {
                vs_render_setFramebufferEffectTint(&colors[2]);
            } else if (_screenTimer == 0x3C) {
                vs_render_setFramebufferEffectScale(&vs_menu_resultsCountdownScale[0]);
            }

            x = 104 - _screenTimer;

            if (x < 45) {
                x = 45;
            }

            _renderStartCountdown(160, 120, x);

        } else {
            x = _screenTimer % 15;

            if (x > 7) {
                x = 7;
            }

            x = countdownOffsets[x];

            _renderStartCountdown(x + 160, 120, _screenTimer);
        }

        ++_screenTimer;

        if (_screenTimer >= 62) {
            ++_screenState;
        }

    } else if (_screenState == 4) {
        vs_state_selectTickSpeed(2);
        vs_render_setFramebufferEffectScale(&vs_menu_resultsCountdownScale[2]);
        vs_render_setFramebufferEffectEnabled(0);
        vs_render_retireTexturePages(0x1D, 2, 5);
        _disRelease();

        return 1;
    }

    return 0;
}

void _renderTimeAttackHeader(int x, int y, int timer)
{
    static P_CODE colors[] = { { 128, 96, 64 }, { 200, 180, 160 }, { 128, 96, 64 } };

    if (timer < 0) {
        timer = 0;
    }

    if (timer > 0x40) {
        timer = 0x40;
    }

    if (timer > 0) {

        colors[0].code = timer;
        colors[1].code = timer;
        x -= (_disMap[disIndexAttack0TimeAttack].w
                 + _disMap[disIndexAttack0TimeAttack + 1].w)
          >> 1;

        _renderTexturePopIn(x, y, 100, colors);
        _renderTexturePopIn(x + _disMap[disIndexAttack0TimeAttack].w, y,
            disIndexAttack0TimeAttack + 1, &colors[1]);
    }
}

static void _renderTextureFadeIn(int, int, int, int);
static void _renderTextureFadeInClut(int, int, int, int, int);

void _renderCourse(int x, int y, int timer)
{
    int new_var;

    if (timer > 64) {
        timer = 64;
    }

    if (timer > 0) {
        x -= (_disMap[disIndexAttack0Course].w + 24) >> 1;

        _renderTextureFadeIn(x, y, disIndexAttack0Course, timer);

        new_var = x + 12;

        _renderTextureFadeInClut(new_var + _disMap[disIndexAttack0Course].w, y - 1,
            vs_main_stateFlags.timeAttackBoss + 1, timer, 64);
    }
}

void _renderBossName(int x, int y, int timer)
{
    if (timer > 64) {
        timer = 64;
    }

    if (timer > 0) {
        if (vs_main_stateFlags.timeAttackBoss != 6) {

            _renderTextureFadeIn(x
                                     - (_disMap[vs_main_stateFlags.timeAttackBoss
                                                + disIndexAttack0Minotaur]
                                             .w
                                         >> 1),
                y, vs_main_stateFlags.timeAttackBoss + disIndexAttack0Minotaur, timer);

        } else {
            x -= (_disMap[disIndexAttack0Death].w + _disMap[disIndexAttack0OgreZombie].w)
              >> 1;

            _renderTextureFadeIn(x, y, disIndexAttack0Death, timer);

            x += _disMap[disIndexAttack0Death].w;

            _renderTextureFadeIn(x, y, disIndexAttack0OgreZombie, timer);
        }
    }
}

static void _renderTime(int, int, int, int, int);

void _renderBestTimeHeader(int x, int y, int timer)
{
    if (timer > 64) {
        timer = 64;
    }

    if (timer > 0) {
        int new_var;
        x -= (_disMap[disIndexAttack0BestTime].w + 96) >> 1;

        _renderTextureFadeIn(x, y, disIndexAttack0BestTime, timer);

        x++;
        new_var = x + 11;

        _renderTime(new_var + _disMap[disIndexAttack0BestTime].w, y + 2, timer,
            vs_main_scoredata.bossTimeTrialScores[vs_main_stateFlags.timeAttackBoss][0]
                .time,
            0);
    }
}

void _renderStartCountdown(int x, int y, int timer)
{
    int temp_a2 = (timer / 15) + disIndexAttack0Three;

    _renderTextureFadeIn(
        x - (_disMap[temp_a2].w / 2), y - (_disMap[temp_a2].h / 2), temp_a2, timer % 15);
}

#ifdef ROOD_PC
/* The frame's palette pulse (ui_damage.h pc_frame_art_ramp_note), kept by the host for the sprites that read it (_pcExecMenu). */
#define PC_NOTE_PULSE(weight, a, b) pc_frame_art_ramp_note(weight, _disColours(128), &_clutBuf[a], &_clutBuf[b])
#else
#define PC_NOTE_PULSE(weight, a, b)
#endif

void _pulseTimeAttackEnd(int arg0)
{
    int var_a1;
    int r;
    int g;
    int b;
    int i;
    int new_var3;
    int new_var4;

    for (i = 0; i < 32; ++i) {

        b = _clutBuf[128 + i];

        var_a1 = ((_clutBuf[32 + i] & 0x1F) * arg0)
               + ((_clutBuf[96 + i] & 0x1F) * (16 - arg0));

        r = (var_a1 / 16) & 0x1F;

        g = ((_clutBuf[32 + i] & 0x3E0) * arg0)
          + ((_clutBuf[96 + i] & 0x3E0) * (16 - arg0));

        new_var4 = r | ((g / 16) & 0x3E0);

        b = ((_clutBuf[32 + i] & 0x7C00) * arg0)
          + ((_clutBuf[96 + i] & 0x7C00) * (16 - arg0));

        new_var3 = (b / 16) & 0x7C00;

        _clutBuf[128 + i] = (new_var4 | new_var3) | (_clutBuf[32 + i] & 0x8000);
    }

    pc_image_write(_disPalette(), 0, 0, 160, 1, _clutBuf);
    PC_NOTE_PULSE(arg0, 32, 96);
}

void _pulseCubePuzzleEnd(int arg0)
{
    int var_a1;
    int b;
    int var_a2;
    int i;
    int r;
    int new_var3;
    int new_var4;

    for (i = 0; i < 32; ++i) {

        b = _clutBuf[128 + i];

        var_a1 = ((_clutBuf[96 + i] & 0x1F) * arg0)
               + ((_clutBuf[64 + i] & 0x1F) * (16 - arg0));

        r = (var_a1 / 16) & 0x1F;

        var_a2 = ((_clutBuf[96 + i] & 0x3E0) * arg0)
               + ((_clutBuf[64 + i] & 0x3E0) * (16 - arg0));

        new_var4 = r | ((var_a2 / 16) & 0x3E0);

        b = ((_clutBuf[96 + i] & 0x7C00) * arg0)
          + ((_clutBuf[64 + i] & 0x7C00) * (16 - arg0));

        new_var3 = (b / 16) & 0x7C00;

        _clutBuf[128 + i] = (new_var4 | new_var3) | (_clutBuf[96 + i] & 0x8000);
    }

    pc_image_write(_disPalette(), 0, 0, 160, 1, _clutBuf);
    PC_NOTE_PULSE(arg0, 96, 64);
}

void _renderCongratulations(int x, int y, int timer)
{
    static P_CODE colors[] = { { 128, 96, 64 }, { 200, 180, 160 }, { 128, 96, 64 } };

    if (timer < 0) {
        timer = 0;
    }

    if (timer > 64) {
        timer = 64;
    }

    if (timer > 0) {
        colors[0].code = timer;
        colors[1].code = timer;
        x -= (_disMap[disIndexRank0Congratulations].w
                 + _disMap[disIndexRank0Congratulations + 1].w)
          >> 1;

        _renderTexturePopIn(x, y, disIndexRank0Congratulations, colors);
        _renderTexturePopIn(x + _disMap[disIndexRank0Congratulations].w, y,
            disIndexRank0Congratulations + 1, &colors[1]);
    }
}

void _renderScore(int x, int y, int timer, int arg3 __attribute__((unused)))
{
    static P_CODE colors[] = { { 100, 180, 220 }, { 100, 180, 220 } };

    char buf[16];
    int i;
    int new_var;

    if (timer < 0) {
        timer = 0;
    }

    if (timer > 64) {
        timer = 64;
    }

    if (timer > 0) {
        colors[0].code = timer;

        sprintf(buf, "%09d", _score);
        PC_MENUF_CALL(LINE, x, y, disIndexRank0Score, _score, 0, NULL);

        new_var = _disMap[disIndexRank0Score].w + _disMap[disIndexRank0Colon].w;
        x -= (((_disMap[disIndexRank0Comma].w * 2)
                  + (new_var + _disMap[disIndexRank0Pts].w))
                 + 116)
          >> 1;

        _renderTextureFadeInTint(x, y, disIndexRank0Score, colors);

        x += _disMap[disIndexRank0Score].w;

        _renderTextureFadeInTint(x, y + 7, disIndexRank0Colon, colors);

        i = 2;
        x = (x + i) + _disMap[disIndexRank0Colon].w;

        for (i = 0; i < 9; ++i) {
            _renderTextureFadeInTint(x, y + 3, buf[i] - '0', colors);

            x += 0xC;

            if ((i == 2) || (i == 5)) {
                _renderTextureFadeInTint(x, y + 14, 10, colors);

                x += _disMap[disIndexRank0Comma].w + 3;
            }
        }

        _renderTextureFadeInTint(x, y + 8, disIndexRank0Pts, colors);
    }
}

void _renderIncrementalScore(int x, int y, int timer, int arg3 __attribute__((unused)))
{
    static P_CODE colors[] = { { 100, 180, 220 }, { 100, 180, 220 } };

    char buf[16];
    int temp_s2;
    int i;
    int v;

    if (timer < 0) {
        timer = 0;
    }
    if (timer > 64) {
        timer = 64;
    }
    if (timer <= 0) {
        return;
    }

    temp_s2 = x + (timer * 8);

    if ((_score != 0) && (timer >= 32)) {

        if (_onScreenScore == 0) {

            _incrementingScore = 1;

            vs_main_playSfxDefault(0x7E, 0x72);
        }

        if ((_onScreenScore == _score) && (_incrementingScore != 0)) {

            _incrementingScore = 0;

            vs_audio_stopSfx(0x7E, 0x72);
            vs_main_playSfxDefault(0x7E, 0x73);
        }
    }

    if (timer >= 32) {
        _onScreenScore = (_score >> 5) * (timer - 32);
    }

    if (timer == 64) {
        _onScreenScore = _score;
    }

    sprintf(buf, "%09d", _onScreenScore);
    PC_MENUF_CALL(LINE, x, y, disIndexRank0Score, _score, 0, NULL);

    v = _disMap[disIndexRank0Score].w + _disMap[disIndexRank0Colon].w
      + _disMap[disIndexRank0Pts].w;
    x -= (((_disMap[disIndexRank0Comma].w * 2) + v) + 116) >> 1;

    _renderTextureWipe(x, y, disIndexRank0Score, colors, temp_s2);

    x += _disMap[disIndexRank0Score].w;

    _renderTextureWipe(x, y + 7, disIndexRank0Colon, colors, temp_s2);

    i = 2;
    x = x + i + _disMap[disIndexRank0Colon].w;

    for (i = 0; i < 9; ++i) {
        _renderTextureWipe(x, y + 3, buf[i] - '0', colors, temp_s2);

        x += 12;

        if ((i == 2) || (i == 5)) {
            _renderTextureWipe(x, y + 14, disIndexRank0Comma, colors, temp_s2);

            x += 3 + _disMap[disIndexRank0Comma].w;
        }
    }

    _renderTextureWipe(x, y + 8, 0x14, colors, temp_s2);
}

void _renderMapCompletion(int x, int y, int timer, int arg3 __attribute__((unused)))
{
    static P_CODE colors[] = { { 100, 180, 220 }, { 100, 180, 220 } };

    char buf[4];
    int i;

    if (timer < 0) {
        timer = 0;
    }

    if (timer > 64) {
        timer = 64;
    }

    if (timer > 0) {
        colors[0].code = timer;

        sprintf(buf, "%03d", _mapCompletion);
        PC_MENUF_CALL(LINE, x, y, disIndexRank0MapCompleted, _mapCompletion, 0, NULL);

        x -= (_disMap[21].w + _disMap[26].w + _disMap[19].w + 0x26) >> 1;
        i = 2;

        _renderTextureFadeInTint(x, y, 0x15, colors);

        x += _disMap[21].w;

        _renderTextureFadeInTint(x, y + 7, 0x1A, colors);

        x = x + i + _disMap[26].w;

        for (i = 0; i < 3; ++i) {
            _renderTextureFadeInTint(x, y + 3, buf[i] - '0', colors);

            x += 0xC;
        }

        _renderTextureFadeInTint(x, y + 8, 0x13, colors);
    }
}

void _renderIncrementalMapCompletion(
    int arg0, int arg1, int arg2, int arg3 __attribute__((unused)))
{
    static P_CODE colors[] = { { 100, 180, 220 }, { 100, 180, 220 } };

    char buf[8];
    int temp_s4;
    int i;

    if (arg2 < 0) {
        arg2 = 0;
    }

    if (arg2 > 64) {
        arg2 = 64;
    }

    if (arg2 <= 0) {
        return;
    }

    temp_s4 = arg0 + (arg2 * 8);

    if ((_mapCompletion != 0) && (arg2 >= 32)) {

        if (_onScreenMapCompletion == 0) {
            _incrementingMapCompletion = 1;

            vs_main_playSfxDefault(0x7E, 0x72);
        }

        if ((_onScreenMapCompletion == _mapCompletion)
            && (_incrementingMapCompletion != 0)) {
            _incrementingMapCompletion = 0;

            vs_audio_stopSfx(0x7E, 0x72);
            vs_main_playSfxDefault(0x7E, 0x73);
        }
    }

    if (arg2 >= 32) {
        if (_mapCompletion >= 32) {
            _onScreenMapCompletion = (_mapCompletion * (arg2 - 32)) >> 5;
        } else if (_onScreenMapCompletion < _mapCompletion) {
            ++_onScreenMapCompletion;
        }
    }

    sprintf(buf, "%03d", _onScreenMapCompletion);
    PC_MENUF_CALL(LINE, arg0, arg1, disIndexRank0MapCompleted, _mapCompletion, 0, NULL);

    arg0 -= (_disMap[disIndexRank0MapCompleted].w + _disMap[disIndexRank0Colon].w
                + _disMap[disIndexRank0Percent].w + 38)
         >> 1;

    _renderTextureWipe(arg0, arg1, disIndexRank0MapCompleted, colors, temp_s4);

    arg0 += _disMap[disIndexRank0MapCompleted].w;
    i = 2;

    _renderTextureWipe(arg0, arg1 + 7, disIndexRank0Colon, colors, temp_s4);
    arg0 = arg0 + i + _disMap[disIndexRank0Colon].w;

    for (i = 0; i < 3; ++i) {
        _renderTextureWipe(arg0, arg1 + 3, buf[i] - '0', colors, temp_s4);

        arg0 += 12;
    }

    _renderTextureWipe(arg0, arg1 + 8, disIndexRank0Percent, colors, temp_s4);
}

void _renderRiskbreakerRankHeader(int x, int y, int timer)
{
    static P_CODE colors[] = { { 200, 80, 20 }, { 200, 80, 20 } };

    if (timer < 0) {
        timer = 0;
    }

    if (timer > 64) {
        timer = 64;
    }

    if (timer > 0) {
        colors[0].code = timer;

        _renderTextureFadeInTint(x - (_disMap[disIndexRank0RiskbreakerRank].w >> 1), y,
            disIndexRank0RiskbreakerRank, colors);
    }
}

void _renderRiskbreakerRank(int x, int y, int timer)
{
    static P_CODE colors[] = { { 128, 128, 128 }, { 128, 128, 128 } };

    int xInset;
    int i;

    if (timer < 0) {
        timer = 0;
    }

    if (timer > 64) {
        timer = 64;
    }

    xInset = 0;

    if (timer > 0) {

        colors[0].code = timer;

        for (i = 0; i < _riskbreakerRanks[_rank][0]; ++i) {
            xInset += _disMap[_riskbreakerRanks[_rank][i + 1]].w;
        }

        xInset /= 2;
        x -= xInset;

        for (i = 0; i < _riskbreakerRanks[_rank][0]; ++i) {
            _renderTexturePopIn(x, y, _riskbreakerRanks[_rank][i + 1], colors);

            x += _disMap[_riskbreakerRanks[_rank][i + 1]].w;
        }
    }
}

void _renderTimeAttackResultsHeader(int x, int y, int timer)
{
    static P_CODE colors[] = { { 128, 128, 128 }, { 128, 128, 128 } };

    if (timer < 0) {
        timer = 0;
    }

    if (timer > 64) {
        timer = 64;
    }

    if (timer > 0) {
        colors[0].code = timer;
        x -= (_disMap[disIndexTime0TimeAttackResults].w
                 + _disMap[disIndexTime0TimeAttackResults + 1].w)
          >> 1;

        _renderTexturePopIn(x, y, disIndexTime0TimeAttackResults, colors);
        _renderTexturePopIn(x + _disMap[disIndexTime0TimeAttackResults].w, y,
            disIndexTime0TimeAttackResults + 1, colors);
    }
}

void _renderTimeAttackRating(int x, int y, int arg2)
{
    int var_a2;

    if (arg2 < 0) {
        arg2 = 0;
    }
    if (arg2 > 64) {
        arg2 = 64;
    }

    if (arg2 <= 0) {
        return;
    }

    if (_timeTrialTime < 7680) {
        var_a2 = 0;
    } else if (_timeTrialTime <= 65535) {
        var_a2 = 1;
    } else if (_timeTrialTime <= 73215) {
        var_a2 = 2;
    } else if (_timeTrialTime <= 131071) {
        var_a2 = 3;
    } else {
        var_a2 = 4;
    }

    _renderTextureFadeIn(x, y, var_a2 + disIndexTime0Excellent, arg2);
}

void _renderTimeAttackRatingWipe(int x, int y, int arg2)
{
    static P_CODE colors[] = { { 128, 128, 128 }, { 128, 128, 128 } };

    int arg3;

    if (arg2 < 0) {
        arg2 = 0;
    }

    if (arg2 > 64) {
        arg2 = 64;
    }

    if (arg2 <= 0) {
        return;
    }

    arg3 = x + (arg2 * 8);

    if (_timeTrialTime < 7680) {
        arg2 = 0;
    } else if (_timeTrialTime <= 65535) {
        arg2 = 1;
    } else if (_timeTrialTime <= 73215) {
        arg2 = 2;
    } else if (_timeTrialTime <= 131071) {
        arg2 = 3;
    } else {
        arg2 = 4;
    }

    _renderTextureWipe(x, y, arg2 + disIndexTime0Excellent, colors, arg3);
}

void _renderHeaderAndTime(int arg0, int arg1, int arg2)
{
    if (arg2 < 0) {
        arg2 = 0;
    }

    if (arg2 > 64) {
        arg2 = 64;
    }

    if (arg2 > 0) {
        _renderTextureFadeIn(arg0, arg1, disIndexTime0Time, arg2);

        arg0 += _disMap[disIndexTime0Time].w;

        _renderTime(arg0, arg1 + 2, arg2, _timeTrialTime, 0);
    }
}

void _renderHeaderAndIncrementalTime(int x, int y, int timer)
{
    int temp_a3;
    int var_a3;
    int* new_var4;

    if (timer < 0) {
        timer = 0;
    }

    if (timer > 64) {
        timer = 64;
    }

    if (timer > 0) {
        _renderTextureFadeIn(x, y, disIndexTime0Time, timer);

        x += _disMap[disIndexTime0Time].w;

        if (timer >= 16) {
            int mins = (_timeTrialTime >> 0x10) & 0xFF;
            int secs = (_timeTrialTime >> 8) & 0xFF;
            int ms = _timeTrialTime & 0xFF;
            temp_a3 = ((mins * 6000) + (secs * 100)) + ms;
            var_a3 = temp_a3;
            var_a3 = ((*(new_var4 = &var_a3)) * (timer - 16)) / 48;
            mins = var_a3 / 6000;
            var_a3 = var_a3 % 6000;
            secs = var_a3 / 100;
            var_a3 = var_a3 % 100;
            var_a3 = (mins << 16) | (secs << 8) | var_a3;
        } else {
            var_a3 = 0;
        }

        _renderTime(x, y + 2, timer, var_a3, 0);
    }
}

void _renderNewRecord(int x, int y, int timer)
{
    if (timer < 0) {
        timer = 0;
    }

    if (timer > 64) {
        timer = 64;
    }

    if (timer > 0) {
        _renderTextureFadeIn(x, y, disIndexTime0NewRecord, timer);
    }
}

void _renderAllStoredTimes(int x, int y, int timer)
{
    int isNewRecord;
    int i;
    int var_s3;

    if (timer < 0) {
        timer = 0;
    }

    if (timer > 64) {
        timer = 64;
    }

    for (i = 0; i < 3; ++i) {

        var_s3 = 32;
        isNewRecord = _newTimeSlot == i;

        if (isNewRecord != 0) {
            var_s3 = 128;
        }

        _renderTime(x - 84, y + i * 20 + 2, timer,
            vs_main_scoredata
                .bossTimeTrialScores[0][vs_main_stateFlags.timeAttackBoss * 3 + i]
                .time,
            isNewRecord);
        _renderTextureFadeInClut((x - _disMap[disIndexTime0First + i].w) - 88, y + i * 20,
            disIndexTime0First + i, timer, var_s3);
    }
}

void _renderStoredTime(int x, int y, int slot, int timer)
{
    int isCurrentTime;
    int colour;

    if (timer < 0) {
        timer = 0;
    }

    if (timer > 64) {
        timer = 64;
    }

    isCurrentTime = _newTimeSlot == slot;
    colour = 32;

    if (isCurrentTime != 0) {
        colour = 128;
    }

    _renderTime(x - 84, y + (slot * 20) + 2, timer,
        vs_main_scoredata.bossTimeTrialScores[vs_main_stateFlags.timeAttackBoss][slot]
            .time,
        isCurrentTime);
    _renderTextureFadeInClut((x - _disMap[slot + disIndexTime0First].w) - 88,
        y + (slot * 20), slot + disIndexTime0First, timer, colour);
}

void _renderTextureFadeIn(int x, int y, int texIndex, int brightness)
{
    _disTexture_t* texture;
    pc_item* poly;

    PC_MENUF_CALL(FADE, x, y, texIndex, brightness, 0, NULL);

    if (brightness <= 0) {
        return;
    }

    poly = _leafItem(PC_ITEM_POLY, 4, PC_ITEM_TEXTURED | PC_ITEM_SEMI);
    texture = &_disMap[texIndex];
    _leafQuad(poly, x, y, texture);

    if (brightness < 8) {
        _leafRgb(poly, 0, brightness * 16, brightness * 16, brightness * 16);
        poly->mode = _disPage(texIndex, semiTransparencyFull);
        poly->clut = _disClut(texIndex, 1);
    } else {
        _leafRgb(poly, 0, 128, 128, 128);
        poly->mode = _disPage(texIndex, 0);
        poly->clut = _disClut(texIndex, 0);
    }
}

/* (colour: where its CLUT starts in the loaded file's palette) */
void _renderTextureFadeInClut(int x, int y, int texIndex, int brightness, int colour)
{
    _disTexture_t* texture;
    pc_item* poly;

    PC_MENUF_CALL(FADE_CLUT, x, y, texIndex, brightness, _disColours(colour), NULL);

    if (brightness <= 0) {
        return;
    }

    poly = _leafItem(PC_ITEM_POLY, 4, PC_ITEM_TEXTURED | PC_ITEM_SEMI);
    texture = &_disMap[texIndex];
    _leafQuad(poly, x, y, texture);

    if (brightness < 8) {
        _leafRgb(poly, 0, brightness * 16, brightness * 16, brightness * 16);
        poly->mode = _disPage(texIndex, semiTransparencyFull);
        poly->clut = _disColours(colour + 16);
    } else {
        _leafRgb(poly, 0, 128, 128, 128);
        poly->mode = _disPage(texIndex, 0);
        poly->clut = _disColours(colour);
    }
}

void _renderTime(int x, int y, int timer, int time, int isNewRecord)
{
    char buf[16];
    int i;
    int s2;

    if (time == 0x800000) {
        sprintf(buf, "------");
    } else {
        sprintf(
            buf, "%02d%02d%02d", (time >> 0x10) & 0xFF, (time >> 8) & 0xFF, time & 0xFF);
    }

    s2 = 32;

    if (isNewRecord != 0) {
        s2 = 128;
    }

    for (i = 0; i < 6; ++i) {
        if (buf[i] == '-') {
            _renderTextureFadeInClut(x, y, disIndexTime0Dash, timer, s2);

            x += 12;
        } else {
            _renderTextureFadeInClut(x, y - 3, buf[i] - '0', timer, s2);

            x += 12;
        }

        if (i == 1) {
            _renderTextureFadeInClut(x, y - 2, disIndexTime0Prime, timer, s2);

            x += 6;

        } else if (i == 3) {
            _renderTextureFadeInClut(x, y - 2, disIndexTime0DoublePrime, timer, s2);

            x += 6;
        }
    }
}

void _renderAnimatedStatWheel(int x, int y, int texId);

void _renderStatWheel(int x, int y, int timer, int arg3)
{
    static P_CODE colors[] = { { 128, 96, 64 }, { 200, 180, 160 } };

    RECT sp18;
    char buf[8];
    pc_item* area;
    int i;
    int j;
    int new_var2;
    int v1;
    int len;
    int temp;

    if (timer < 0) {
        timer = 0;
    }
    if (timer > 64) {
        timer = 64;
    }

    if (timer > 0) {

        colors[0].code = timer;
        PC_MENUF_CALL(LINE, x, y, disIndexRank0Bonus, _elementAnimationState >> 3, disIndexRank0Agl, NULL);
        x -= (_disMap[11].w + _disMap[26].w + _disMap[14].w + _disMap[24].w + 0xE) >> 1;

        _renderTextureFadeInTint(x, y, disIndexRank0Bonus, colors);

        x += _disMap[11].w;

        _renderTextureFadeInTint(x, y, disIndexRank0Colon, colors);

        x += 2 + _disMap[26].w;
        new_var2 = 16;
        area = _leafItem(PC_ITEM_AREA, 0, 0);
        RECT other = vs_main_drawPlace(vs_main_frameBuf + 1);
        _leafArea(area, &other);
        PC_MENUF_CALL(AREA, other.x, other.y, -1, other.w, other.h, NULL);

        sp18.x = other.x;

        sp18.y = y - (_elementAnimationState >> 3);
        sp18.w = 320;
        sp18.h = ((_elementAnimationState >> 3) * 2) + new_var2;

        if (arg3 < 2) {
            int a0 = x;
            int new_var;
            y += 8 + (_buffReelSelection & 0xF);

            for (i = 0; i < 3; ++i) {
                x = a0;
                new_var = i - 1;
                v1 = (_buffReelSelection / 16);
                v1 += new_var;
                temp = v1 & 0xF;

                _renderAnimatedStatWheel(
                    x, y - 1, _buffReels[_buffReelIndex][v1 & 0xF].stat);

                x += _disMap[_buffReels[_buffReelIndex][v1 & 0xF].stat].w;

                _renderAnimatedStatWheel(x, y + 4, disIndexRank0Plus);

                x += _disMap[24].w;

                sprintf(buf, "%d", _buffReels[_buffReelIndex][v1 & 0xF].amount);

                len = strlen(buf);

                for (j = 0; j < len; ++j) {
                    _renderAnimatedStatWheel(x, y - 1, buf[j] - 0x30);
                    x += 0xC;
                }

                y -= 16;
            }

        } else {
            temp = (char)_buffReelSelection / 16;

            _renderTextureFadeInClut(x, y - 1, _buffReels[_buffReelIndex][temp].stat,
                timer, 32);

            x += _disMap[_buffReels[_buffReelIndex][temp].stat].w;

            _renderTextureFadeInClut(
                x, y + 4, disIndexRank0Plus, timer, 32);

            x += _disMap[24].w;

            sprintf(buf, "%d", _buffReels[_buffReelIndex][temp].amount);

            len = strlen(buf);

            for (j = 0; j < len; ++j) {
                _renderTextureFadeInClut(
                    x, y - 1, buf[j] - '0', timer, 32);
                x += 0xC;
            }
        }

        area = _leafItem(PC_ITEM_AREA, 0, 0);
        _leafArea(area, &sp18);
        PC_MENUF_CALL(AREA, sp18.x, sp18.y, -1, sp18.w, sp18.h, NULL);
    }
}

static void _renderPressButtonPromptDraw(int x, int y, int arg2, int arg3);
void _renderPressButtonPrompt(int x, int y, int arg2, int arg3)
{
    PC_MENUF_LAYER(PC_LAYER_MENU_RIGHT, _renderPressButtonPromptDraw(x, y, arg2, arg3)); /* (it slides in from the right edge) */
}
static void _renderPressButtonPromptDraw(int x, int y, int arg2, int arg3)
{
    pc_item* poly;
    int v1;

    PC_MENUF_CALL(PROMPT, x, y, -1, arg2, arg3, NULL);
    PC_MENUF_PROMPT("PRESS", "BUTTON");

    if (arg2 < 0) {
        return;
    }

    v1 = x + 288;

    if (arg2 > 48) {
        arg2 = 48;
    }

    x = (v1 - (arg2 * 6));

    vs_battle_renderTextRawColor(
        "PRESS", vs_getXY_2(x + 18, y), vs_getRGB888(255, 128, 128), NULL);
    vs_battle_renderTextRawColor(
        "BUTTON", vs_getXY_2(x + 18, y + 10), vs_getRGB888(255, 128, 128), NULL);

    y += 22;

    if ((arg3 & 0xF) < 9) {
        v1 = y - 16;
        y = v1 + ((arg3 & 0xF) >> 1);
    } else {
        v1 = y - 10;
        y = v1 - ((arg3 & 0xF) >> 2);
    }

    poly = _leafItem(PC_ITEM_POLY, 4, PC_ITEM_TEXTURED | PC_ITEM_RAW);
    poly->x[0] = (short)x, poly->y[0] = (short)(y - 2);
    poly->x[1] = (short)(x + 16), poly->y[1] = (short)(y - 2);
    poly->x[2] = (short)x, poly->y[2] = (short)(y + 14);
    poly->x[3] = (short)(x + 16), poly->y[3] = (short)(y + 0xE);
    poly->u[0] = 32, poly->v[0] = 128;
    poly->u[1] = 48, poly->v[1] = 128;
    poly->u[2] = 32, poly->v[2] = 144;
    poly->u[3] = 48, poly->v[3] = 144;
    poly->mode = getTPage(0, 0, 768, 0);
    poly->clut = getClut(944, 223);
}

#include "pc/src/game/renderTextures.h"

/* One line of the stat wheel's picture: its texels' row texY, with the CLUT `colour` colours into the palette and the blend given (-1: the
 * page's own). */
static void _wheelLine(int x, int y, int texY, int texId, int brightness, int colour, int blend)
{
    pc_item* poly = _leafItem(PC_ITEM_POLY, 4, PC_ITEM_TEXTURED | PC_ITEM_SEMI);
    poly->x[0] = (short)x, poly->y[0] = (short)y;
    poly->x[1] = (short)(_disMap[texId].w + x), poly->y[1] = (short)y;
    poly->x[2] = (short)x, poly->y[2] = (short)(y + 1);
    poly->x[3] = (short)(_disMap[texId].w + x), poly->y[3] = (short)(y + 1);
    poly->u[0] = (unsigned char)_disMap[texId].x, poly->v[0] = (unsigned char)texY;
    poly->u[1] = (unsigned char)(_disMap[texId].x + _disMap[texId].w), poly->v[1] = (unsigned char)texY;
    poly->u[2] = (unsigned char)_disMap[texId].x, poly->v[2] = (unsigned char)(texY + 1);
    poly->u[3] = (unsigned char)(_disMap[texId].x + _disMap[texId].w), poly->v[3] = (unsigned char)(texY + 1);
    _leafRgb(poly, 0, brightness, brightness, brightness);
    poly->clut = _disColours(colour);
    poly->mode = _disPage(texId, blend >= 0 ? blend : 0);
}

void _renderAnimatedStatWheel(int x, int y, int texId)
{
    int i;
    int brightness;
    int texY = _disMap[texId].y;

    PC_MENUF_CALL(WHEEL, x, y, texId, 0, 0, NULL);

    for (i = 0; i < _disMap[texId].h; ++i, ++y, ++texY) {

        if (y < 190) {
            brightness = 128 - ((189 - y) * 16);

            if (brightness < 0) {
                brightness = 0;
            }

            _wheelLine(x, y, texY, texId, brightness, 48, semiTransparencyFull);
            _wheelLine(x, y, texY, texId, brightness, 48, semiTransparencySubtract);

        } else if (y >= 206) {

            brightness = 128 - ((y - 206) * 16);

            if (brightness < 0) {
                brightness = 0;
            }

            _wheelLine(x, y, texY, texId, brightness, 48, semiTransparencyFull);
            _wheelLine(x, y, texY, texId, brightness, 48, semiTransparencySubtract);

        } else {
            _wheelLine(x, y, texY, texId, 128, 32, -1);
        }
    }
}

static void _nop0(void);

static short _puzzleParTime;
static short _puzzleRankCap;

int _initCubePuzzleStart(void)
{
    static vs_main_DiscRead _iqDisCdSlot;
    static void* _iqDisData;
    PC_SNAPSHOT_POINTERS(_iqDisData, 1);

    vs_battle_room* room;

    struct {
        short zoneId;
        short mapId;
        short par;
        short rankCap;
    }* puzzleData;

    if (vs_battle_submenuState == 0) {

        vs_render_reserveTexturePages(0x1D, 2, 5);

        _iqDisData = VS_HEAP_BYTES_R(tim_file, _disFiles[iqDis].size);
        _iqDisCdSlot = vs_main_allocateAssetFileSlot(&_disFiles[iqDis]);

        vs_main_cdEnqueue(_iqDisCdSlot, _iqDisData);

        ++vs_battle_submenuState;

    } else if (vs_battle_submenuState == 1) {
        /* (the file is in: a read is in when it is queued; the step stays, as the original's poll) */
        int i;
        TIM_IMAGE tim;
        for (i = 0; i < 2; ++i) {

            vs_battle_parseTim(_iqDisData + i * 0x8220, &tim);

            if (tim.paddr != NULL) {
                _disWriteSheet(iqDis, i, &tim);
            }

            if (i == 0) {
                if (tim.caddr != NULL) {
                    tim.caddr[0] = 0;

                    _disWritePalette(iqDis, &tim, 160);
                    vs_main_memcpy(_clutBuf, tim.caddr, sizeof _clutBuf);
                }
            }
        }

        _puzzleParTime = 600;
        _puzzleRankCap = 1;
        room = vs_battle_roomData.sectionF->rooms;
        puzzleData = _iqDisData + 0x10440;

        for (i = 0; i < 64; ++i, ++puzzleData) {
            if ((puzzleData->zoneId == room->zoneId)
                && (puzzleData->mapId == room->mapId)) {
                _puzzleParTime = puzzleData->par;
                _puzzleRankCap = puzzleData->rankCap;
                break;
            }
        }

        vs_main_freeCdQueueSlot(_iqDisCdSlot);

        ++vs_battle_submenuState;
    } else {
        vs_main_freeHeapR(_iqDisData);
        _iqDisData = NULL;

        _onScreenMapCompletion = 0;
        _onScreenScore = 0;
        _screenTimer = 0;
        _screenState = 0;
        _elementAnimationState = 0;
        _buffReelSelection = 0;
        vs_battle_submenuState = 0;

        _nop0();
        return 1;
    }

    return 0;
}

int _initCubePuzzleEnd(void)
{
    if (vs_main_stateFlags.puzzleSetMaxTimer != 0) {
        vs_main_stateFlags.puzzleTimerMins = 59;
        vs_main_stateFlags.puzzleTimerSeconds = 59;
        vs_main_stateFlags.puzzleSetMaxTimer = 0;
        vs_main_stateFlags.puzzleTimerHundredths = 99;
    }

    return _initCubePuzzleStart();
}

int _initCubePuzzleQuit(void)
{
    static vs_main_DiscRead _escDisCdSLot;
    static void* _escDisData;
    PC_SNAPSHOT_POINTERS(_escDisData, 1);

    TIM_IMAGE tim;
    int i;

    if (vs_battle_submenuState == 0) {

        vs_render_reserveTexturePages(0x1D, 1, 5);

        _escDisData = VS_HEAP_BYTES_R(tim_file, _disFiles[escDis].size);
        _escDisCdSLot = vs_main_allocateAssetFileSlot(&_disFiles[escDis]);

        vs_main_cdEnqueue(_escDisCdSLot, _escDisData);

        ++vs_battle_submenuState;

    } else if (vs_battle_submenuState == 1) {
        /* (the file is in: a read is in when it is queued; the step stays, as the original's poll) */
        for (i = 0; i <= 0; ++i) {

            vs_battle_parseTim(_escDisData + i * 0x8220, &tim);

            if (tim.paddr != NULL) {
                _disWriteSheet(escDis, i, &tim);
            }

            if ((i == 0) && (tim.caddr != NULL)) {
                *tim.caddr = 0;

                _disWritePalette(escDis, &tim, 160);
                vs_main_memcpy(_clutBuf, tim.caddr, sizeof _clutBuf);
            }
        }

        vs_main_freeCdQueueSlot(_escDisCdSLot);

        ++vs_battle_submenuState;
    } else {
        vs_main_freeHeapR(_escDisData);
        _escDisData = NULL;

        _onScreenMapCompletion = 0;
        _onScreenScore = 0;
        _screenTimer = 0;
        _screenState = 0;
        _elementAnimationState = 0;
        _buffReelSelection = 0;
        vs_battle_submenuState = 0;
        return 1;
    }

    return 0;
}

static void _renderEvolveOrDie(int arg0, int arg1, int arg2);
static void _renderAverageTimeHeader(int arg0, int arg1, int arg2);
static void _renderCubePuzzleTime(int arg0, int arg1, int arg2);

int _renderCubePuzzleStart(void)
{
    if (_screenState != 0) {
        return 0;
    }

    if (_screenTimer == 0) {
        vs_main_playSfxDefault(0x7E, 0x7D);
    }

    if (_screenTimer == 30) {
        vs_main_playSfxDefault(0x7E, 0x7D);
    }

    _renderEvolveOrDie(160, 64, _screenTimer);
    _renderAverageTimeHeader(128, 116, _screenTimer - 15);
    _renderCubePuzzleTime(192, 144, _screenTimer - 30);
    _renderPressButtonPrompt(214, 187, _screenTimer - 30, _screenTimer);

    if (_screenTimer < 32767) {
        ++_screenTimer;
    }

    if (vs_main_buttonsPressed.all & PAD_CIRCLE) {
        if (_screenTimer >= 78) {

            vs_audio_stopSfx(126, 0);
            vs_render_retireTexturePages(29, 2, 5);
            _disRelease();

            return 1;
        }

        vs_audio_stopSfx(126, 0);

        _screenTimer = 78;
    }

    return 0;
}

static void _renderFoodchain(int arg0, int arg1, int arg2);
static void _renderCubePuzzleRank(int arg0, int arg1, int arg2, int arg3);
static void _renderCubePuzzleIncrementalTime(int arg0, int arg1, int arg2);
static void _nop1(void);

int _renderCubePuzzleEnd(void)
{
    static int _puzzleModeRankPoints[] = { 100, 200, 400, 600, 800, 1000, 2000, 3000,
        4000, 5000, 6000, 7000, 8000, 9000, 10000, 20000 };

    int var_v0;

    _pulseCubePuzzleEnd((vs_core_mathSineQ12(_elementAnimationState) / 512) + 8);

    _elementAnimationState = (_elementAnimationState + 64) & 0xFFF;

    if (_screenState == 0) {
        int rank = ((vs_main_stateFlags.puzzleTimerMins * 6000)
                    + (vs_main_stateFlags.puzzleTimerSeconds * 100)
                    + vs_main_stateFlags.puzzleTimerHundredths);
        rank -= (_puzzleParTime * 100);

        if (rank <= 0) {
            rank = 15 - _puzzleRankCap;
        } else {
            --rank;
            rank = rank / 200;
            var_v0 = 1;
            rank = 15 - (_puzzleRankCap + (rank + var_v0));

            if (rank >= 16) {
                rank = 15;
            }

            if (rank < 0) {
                rank = 0;
            }
        }

        if (_screenTimer == 16) {
            vs_main_playSfxDefault(0x7E, 0x72);
        }

        if (_screenTimer == 64) {
            vs_audio_stopSfx(0x7E, 0x72);
            vs_main_playSfxDefault(0x7E, 0x73);
        }

        if (_screenTimer == 67) {
            vs_main_playSfxDefault(0x7E, 0x7D);
        }

        if (_screenTimer == 75) {
            vs_main_playSfxDefault(0x7E, 0x7D);
        }

        if (_screenTimer == 90) {
            vs_main_playSfxDefault(0x7E, 0x7D);
        }

        _renderCubePuzzleIncrementalTime(88, 64, _screenTimer);
        _renderFoodchain(160, 100, _screenTimer - 75);
        _renderCubePuzzleRank(160, 124, _screenTimer - 90, rank);
        _renderPressButtonPrompt(214, 187, _screenTimer - 90, _screenTimer);

        if (_screenTimer < 32767) {
            ++_screenTimer;
        }

        if (vs_main_buttonsPressed.all & PAD_CIRCLE) {
            if (_screenTimer >= 138) {

                vs_audio_stopSfx(0x7E, 0);
                vs_render_retireTexturePages(0x1D, 2, 5);
                _disRelease();

                vs_main_scoredata.miscScore += _puzzleModeRankPoints[rank];

                _nop1();

                return 1;
            }

            vs_audio_stopSfx(0x7E, 0);

            _screenTimer = 138;
        }
    }

    return 0;
}

static void _renderGivingUp(int arg0, int arg1);
static void _renderChicken(int arg0, int arg1);

int _renderCubePuzzleQuit(void)
{
    _pulseCubePuzzleEnd((vs_core_mathSineQ12(_elementAnimationState) / 512) + 8);

    _elementAnimationState = (_elementAnimationState + 64) & 0xFFF;

    if (_screenState != 0) {
        return 0;
    }

    if (_screenTimer == 0) {
        vs_main_playSfxDefault(0x7E, 0x7A);
    }

    if (_screenTimer == 15) {
        vs_main_playSfxDefault(0x7E, 0x7A);
    }

    _renderGivingUp(64, _screenTimer);
    _renderChicken(100, _screenTimer - 15);
    _renderPressButtonPrompt(214, 187, _screenTimer - 15, _screenTimer);

    if (_screenTimer < 0x7FFF) {
        ++_screenTimer;
    }

    if (vs_main_buttonsPressed.all & PAD_CIRCLE) {
        if (_screenTimer > 62) {

            vs_audio_stopSfx(0x7E, 0);
            vs_render_retireTexturePages(0x1D, 1, 5);
            _disRelease();
            _nop1();

            return 1;
        }

        _screenTimer = 63;

        vs_audio_stopSfx(0x7E, 0);
    }

    return 0;
}

void _renderGivingUp(int arg0, int arg1)
{
    if (arg1 < 0) {
        arg1 = 0;
    }
    if (arg1 > 64) {
        arg1 = 64;
    }
    if (arg1 > 0) {
        _renderTextureFadeIn(0, arg0, disIndexEsc0GivingUp, arg1);
        _renderTextureFadeIn(160, arg0, disIndexEsc0GivingUp + 1, arg1);
    }
}

void _renderChicken(int arg0, int arg1)
{
    if (arg1 < 0) {
        arg1 = 0;
    }

    if (arg1 > 64) {
        arg1 = 64;
    }

    if (arg1 > 0) {
        _renderTextureFadeIn(0, arg0, disIndexEsc0Chicken, arg1);
        _renderTextureFadeIn(0xA0, arg0, disIndexEsc0Chicken + 1, arg1);
    }
}

void _renderEvolveOrDie(int x, int y, int step)
{
    static P_CODE colors[] = { { 128, 96, 64 }, { 200, 180, 160 }, { 128, 96, 64 } };

    if (step < 0) {
        step = 0;
    }

    if (step > 64) {
        step = 64;
    }

    if (step > 0) {
        colors[0].code = step;
        colors[1].code = step;
        x -= (_disMap[disIndexIq0EvolveOrDie].w + _disMap[disIndexIq0EvolveOrDie + 1].w)
          >> 1;

        _renderTexturePopIn(x, y, disIndexIq0EvolveOrDie, colors);
        _renderTexturePopIn(x + _disMap[disIndexIq0EvolveOrDie].w, y,
            disIndexIq0EvolveOrDie + 1, &colors[1]);
    }
}

void _renderFoodchain(int x, int y, int timer)
{
    static P_CODE colors[] = { { 128, 96, 64 }, { 200, 180, 160 }, { 128, 96, 64 } };

    if (timer < 0) {
        timer = 0;
    }

    if (timer > 64) {
        timer = 64;
    }

    if (timer > 0) {
        colors[0].code = timer;
        colors[1].code = timer;
        x -= (_disMap[disIndexIq0Foodchain].w + _disMap[disIndexIq0Foodchain + 1].w) >> 1;

        _renderTexturePopIn(x, y, disIndexIq0Foodchain, colors);
        _renderTexturePopIn(
            x + _disMap[disIndexIq0Foodchain].w, y, disIndexIq0Foodchain + 1, &colors[1]);
    }
}

void _renderAverageTimeHeader(int x, int y, int timer)
{
    if (timer > 64) {
        timer = 64;
    }

    if (timer > 0) {
        _renderTextureFadeIn(x - (_disMap[disIndexIq0AverageTime].w >> 1), y,
            disIndexIq0AverageTime, timer);
    }
}

void _renderCubePuzzleTime(int x, int y, int timer)
{
    if (timer > 64) {
        timer = 64;
    }

    if (timer > 0) {
        int new_var = (_puzzleParTime % 60) << 0x10;

        _renderTime(x, y, timer, ((_puzzleParTime / 60) << 0x10) | (new_var >> 8), 0);
    }
}

void _renderCubePuzzleRank(int x, int y, int timer, int rank)
{
    static P_CODE colors[] = { { 128, 128, 128 }, { 128, 128, 128 } };

    if (timer < 0) {
        timer = 0;
    }

    if (timer > 64) {
        timer = 64;
    }

    if (timer > 0) {
        colors[0].code = timer;

        _renderTexturePopIn(x - (_disMap[rank + disIndexIq1GameDesigner].w >> 1), y,
            rank + disIndexIq1GameDesigner, colors);
    }
}

void _renderCubePuzzleIncrementalTime(int x, int y, int timer)
{
    int temp_a3;
    int time;
    int new_var2;
    int* new_var4;

    if (timer < 0) {
        timer = 0;
    }

    if (timer > 64) {
        timer = 64;
    }

    if (timer <= 0) {
        return;
    }

    _renderTextureFadeIn(x, y, 72, timer);

    x += _disMap[72].w;

    if (timer >= 16) {
        temp_a3 = vs_main_stateFlags.puzzleTimerSeconds;
        new_var2 = vs_main_stateFlags.puzzleTimerMins;
        temp_a3 = ((new_var2 * 6000) + (temp_a3 * 100))
                + vs_main_stateFlags.puzzleTimerHundredths;
        time = temp_a3;
        time = ((*(new_var4 = &time)) * (timer - 16)) / 48;
        new_var2 = time / 6000;
        time = time % 6000;
        temp_a3 = time / 100;
        time = time % 100;
        time = (new_var2 << 0x10) | (temp_a3 << 8) | time;
    } else {
        time = 0;
    }

    _renderTime(x, y + 2, timer, time, 0);
}

void _determineRank(void)
{
    static short titleThresholds[16] = { 16, 12, 8 };
    static u_int rankScores[] = { 100000000, 75000000, 60000000, 40000000, 32000000,
        24000000, 16000000, 12000000, 8000000, 5000000, 4000000, 3000000, 2000000,
        1000000, 500000, 0 };

    int unlockedTitles;
    int i;
    int flag;

    for (i = 0, unlockedTitles = 0, flag = 1; i < 16; ++i) {
        if (vs_main_scoredata.titles & (flag << i)) {
            ++unlockedTitles;
        }
    }

    for (i = 0; i < 16; ++i) {
        if (unlockedTitles >= titleThresholds[i]) {
            if (_score >= rankScores[i]) {
                _rank = i;
                return;
            }
        }
    }
}

void _calculateScore(void)
{
    short classPoints[] = { 20, 20, 40, 80, 100, 60 };
    short weaponClassPoints[] = { 20, 40, 20, 100, 60, 100, 60, 100, 80, 60 };
    int i;

    _score = 0;

    for (i = 0; i < 6; ++i) {
        _score += vs_main_scoredata.enemyKills[i] * classPoints[i];
    }

    for (i = 0; i < 10; ++i) {
        _score += vs_main_scoredata.weaponAttacks[i] * weaponClassPoints[i];
    }

    for (i = 0; i < 8; ++i) {
        if ((vs_main_scoredata.bossTimeTrialScores[i][0].time) != 0x800000) {
            _score += 20000;
        }
    }

    if (vs_main_scoredata.maxChain < 6) {
        _score += vs_main_scoredata.maxChain * 10;
    } else if (vs_main_scoredata.maxChain < 11) {
        _score += vs_main_scoredata.maxChain * 20;
    } else if (vs_main_scoredata.maxChain < 16) {
        _score += vs_main_scoredata.maxChain * 40;
    } else if (vs_main_scoredata.maxChain < 21) {
        _score += vs_main_scoredata.maxChain * 80;
    } else if (vs_main_scoredata.maxChain < 26) {
        _score += vs_main_scoredata.maxChain * 160;
    } else if (vs_main_scoredata.maxChain < 31) {
        _score += vs_main_scoredata.maxChain * 320;
    } else if (vs_main_scoredata.maxChain < 51) {
        _score += vs_main_scoredata.maxChain * 640;
    } else {
        _score += vs_main_scoredata.maxChain * 1280;
    }

    _score += _clearCount * 100000;

    if ((_clearCount != 0) && (vs_main_scoredata.completionTimeMinutes < 600)) {
        if (vs_main_scoredata.completionTimeMinutes >= 540) {
            _score = _score + (_score >> 2);
        } else if (vs_main_scoredata.completionTimeMinutes >= 300) {
            _score = _score + (_score >> 1);
        } else {
            _score = _score * 2;
        }
    }

    _score = _score + vs_main_scoredata.streakScore;
    _score = _score + vs_main_scoredata.miscScore;

    if (_score > 999999999) {
        _score = 999999999;
    }
}

void _nop0(void) { }

void _nop1(void) { }

void _addHealBonus(void)
{
    int new_var = vs_main_scoredata.miscScore + 100000;

    vs_main_scoredata.miscScore = new_var - (vs_main_scoredata.healCount * 100);

    if (vs_main_scoredata.miscScore > 999999999) {
        vs_main_scoredata.miscScore = 999999999;
    }

    vs_main_scoredata.healCount = 0;
}

void _nop2(void) { }

int _getTotalStrength(void)
{
    return vs_battle_actorStats(vs_battle_characterState)->totalStrength;
}

int _getTotalIntelligence(void)
{
    return vs_battle_actorStats(vs_battle_characterState)->totalIntelligence;
}

int _getTotalAgility(void)
{
    return vs_battle_actorStats(vs_battle_characterState)->totalAgility;
}

void _raiseMaxStrength(int amount)
{
    vs_battle_actor2* stats = vs_battle_actorStats(vs_battle_characterState);
    stats->totalStrength += amount;

    if (stats->totalStrength > 999) {
        stats->totalStrength = 999;
    }

    stats->strength += amount;

    if (stats->strength > 999) {
        stats->strength = 999;
    }
}

void _raiseMaxIntelligence(int amount)
{
    vs_battle_actor2* stats = vs_battle_actorStats(vs_battle_characterState);
    stats->totalIntelligence += amount;

    if (stats->totalIntelligence > 999) {
        stats->totalIntelligence = 999;
    }

    stats->intelligence += amount;

    if (stats->intelligence > 999) {
        stats->intelligence = 999;
    }
}

void _raiseMaxAgility(int amount)
{
    vs_battle_actor2* stats = vs_battle_actorStats(vs_battle_characterState);
    stats->totalAgility += amount;

    if (stats->totalAgility > 999) {
        stats->totalAgility = 999;
    }

    stats->agility += amount;

    if (stats->agility > 999) {
        stats->agility = 999;
    }
}

void _raiseMaxHP(int amount)
{
    vs_battle_actor2* stats = vs_battle_actorStats(vs_battle_characterState);
    stats->maxHP += amount;

    if (stats->maxHP > 999) {
        stats->maxHP = 999;
    }

    stats->currentHP += amount;

    if (stats->currentHP > 999) {
        stats->currentHP = 999;
    }
}

void _raiseMaxMP(int amount)
{
    vs_battle_actor2* stats = vs_battle_actorStats(vs_battle_characterState);
    stats->maxMP += amount;

    if (stats->maxMP > 999) {
        stats->maxMP = 999;
    }

    stats->currentMP += amount;

    if (stats->currentMP > 999) {
        stats->currentMP = 999;
    }
}

#ifdef ROOD_PC
/* PC_CLASSIC (classic_hook.h): a frame of MENUF's screen, its calls recorded (the sprites, draw areas and the prompt:
 * pc_hud_menuf); and around both calls the uploads (PC_CLASSIC_IMMEDIATE: _initMenu's TIMs and CLUTs, the end
 * screens' pulsed CLUT row), recorded and, while rood.classic draws them, held back for its uploads. */
int _pcInitMenu(void)
{
    pc_classic_menuf_load load;
    int ret;
    load.screen = vs_main_stateFlags.menuFSubmenu;
    load.phase = 0;
    pc_ui_traced_active(0); /* (the end screen's names: set again as it draws) */
    if (pc_classic_immediate_begin)
        pc_classic_immediate_begin(PC_CLASSIC_SITE_MENUF_LOAD);
    ret = _initMenu();
    if (pc_classic_immediate_site)
        pc_classic_immediate_site(PC_CLASSIC_SITE_MENUF_LOAD, &load);
    return ret;
}
int _pcExecMenu(void)
{
    pc_classic_menuf_load load;
    int ret;
    load.screen = vs_main_stateFlags.menuFSubmenu;
    load.phase = 1;
    memset(&_pcMenuF, 0, sizeof _pcMenuF);
    _pcMenuF.screen = vs_main_stateFlags.menuFSubmenu;
    _pcMenuFOn = 1;
    if (pc_classic_immediate_begin)
        pc_classic_immediate_begin(PC_CLASSIC_SITE_MENUF_LOAD);
    int first = pc_frame_count();
    pc_ui_traced_active(vs_main_stateFlags.menuFSubmenu == 0); /* (its names are the boss-clear screen's pictures) */
    PC_CLASSIC(PC_CLASSIC_SITE_MENUF, &_pcMenuF, 0, 0, ret = _execMenu());
    _pcMenuFOn = 0;
    if (ret)
        pc_ui_traced_active(0);
    /* The end screens' pulse at the display's rate: the sprites that read the pulsed CLUTs as screen art, their palette made between the two
     * frames' weights (gpu_hw.c draw_screen_art); the game's upload stays for its own picture. */
    pc_frame_screen_art_ramp(first, pc_frame_count(), PC_UI_ART_MENUF_PULSE);
    if (pc_classic_immediate_site)
        pc_classic_immediate_site(PC_CLASSIC_SITE_MENUF_LOAD, &load);
    return ret;
}
#endif
