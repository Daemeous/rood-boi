#include "common.h"
#include "gpu.h"
#include "18.h"
#include "build/src/include/lbas.h"
#include "build/src/include/asset_ids.h"
#include "../../SLUS_010.40/main.h"
#include "../BATTLE.PRG/146C.h"
#include "../BATTLE.PRG/2842C.h"
#include "../BATTLE.PRG/30DB0.h"
#include "../BATTLE.PRG/4A0A8.h"
#include "../BATTLE.PRG/573B8.h"
#include "../BATTLE.PRG/5BF94.h"
#include "../BATTLE.PRG/6E644.h"
#include <memory.h>

typedef struct {
    size_t image0Offset;
    size_t image1Offset;
    size_t paletteOffset;
    size_t image2Offset;
    size_t image3Offset;
    size_t image4Offset;
    size_t fixedImageOffset;
    size_t interfaceDataOffset;
} System_dat_h;

void vs_menu_frameworkInitGameInterface(void*);
static void func_800FA6B8(void);
void _initScriptFunctionTable(void);
static void vs_actors_spawnAshleyWithEquipment(void);
void func_800FA7B0(void);

#pragma vsstring(start)

// Defaulted elements deliberately omitted for brevity, refer to the definition of
// vs_battle_charInitData if you need to modify these.
static vs_battle_charInitData vs_actors_ashleyInitialLoadout = {
    .subType      = 174,
    .reach        = 7,
    .name         = "Ashley|>6|Riot\0",
    .hp           = 250,
    .mp           = 50,
    .strength     = 100,
    .intelligence = 100,
    .agility      = 100,
    .unk23        = 1,
    .unk24        = 2,
    .walkSpeed    = 10,
    .unk26        = 4,
    .runSpeed     = 20,
    .unk30        = 4,
    .unk32        = 3,
    .weapon = {
        .blade = {
            .id           = 14,
            .subId        = 14,
            .wepId        = 16,
            .category     = 2,
            .strength     = 9,
            .intelligence = 1,
            .agility      = -3,
            .currentDp    = 12600,
            .maxDp        = 12600,
            .maxPp        = 136,
            .damageType   = 2,
            .costType     = 2,
            .cost         = 1,
            .range        = {
                .range            = 3,
                .unk1             = 2,
                .unk2             = 3,
                .attackShape      = 1,
            },
            .classes      = {-1, -1, -2, -1, -1, -5},
            .affinities   = {8, 5, 5, -3, -3, 2, 2, 0},
        },
        .grip = {
            .id           = 96,
            .subId        = 1,
            .category     = 1,
            .strength     = 1,
            .agility      = -1,
            .types        = {0, 0, 4, 1},
        },
        .material = 3,
        .name = "Fandango\0",
    },
    .accessory = {
        .equip = {
            .id           = 223,
            .subId        = 97,
            .category     = 7,
            .intelligence = 1,
            .classes      = {0, 0, 5, -5, -5, 5},
            .affinities   = {5, 0, 0, 0, 0, 5, -5, 0},
        },
    },
    .limbs = {
        {
            .hp = 200,
            .actions = {
                {.id = 1},
                {.index = 1},
                {.index = 2},
                {.index = 3},
            },
            .armor = {
                .equip = {
                    .id           = 191,
                    .subId        = 65,
                    .category     = 5,
                    .strength     = 1,
                    .intelligence = 13,
                    .currentDp    = 3350,
                    .maxDp        = 3350,
                    .types        = {0, 1, 0, 0},
                    .affinities   = {2, 5, 5, -1, -1, -5, -5, 0},
                },
                .material = 2,
                .unk32    = 1,
            },
            .dpSplash = {100, 0, 0, 5, 0, 0},
        },
        {
            .hp = 200,
            .actions = {
                {.id = 1},
                {.index = 1},
                {.index = 2},
                {.index = 3},
            },
            .armor = {
                .equip = {
                    .id           = 191,
                    .subId        = 65,
                    .category     = 5,
                    .strength     = 1,
                    .intelligence = 13,
                    .currentDp    = 3350,
                    .maxDp        = 3350,
                    .types        = {0, 1, 0, 0},
                    .affinities   = {2, 5, 5, -1, -1, -5, -5, 0},
                 },
                .material = 2,
                .unk32    = 1,
            },
            .dpSplash = {0, 100, 0, 5, 0, 0},
        },
        {
            .hp = 200,
            .actions = {
                {0},
                {.index = 1},
                {.index = 2},
                {.index = 3},
            },
            .armor = {
                .equip = {
                    .id           = 143,
                    .subId        = 17,
                    .category     = 2,
                    .strength     = 1,
                    .intelligence = 8,
                    .currentDp    = 3800,
                    .maxDp        = 3800,
                    .affinities = {2, 5, 5, -1, -1, -5, -5, 0},
                },
                .material = 2,
                .unk32    = 1,
            },
            .dpSplash = {0, 0, 100, 10, 0, 0},
        },
        {
            .hp = 200,
            .actions = {
                {0},
                {.index = 1},
                {.index = 2},
                {.index = 3},
            },
            .armor = {
                .equip = {
                    .id           = 159,
                    .subId        = 33,
                    .category     = 3,
                    .strength     = 5,
                    .intelligence = 10,
                    .currentDp    = 5500,
                    .maxDp        = 5500,
                    .types        = {0, 1, 1, 0},
                    .affinities   = {2, 5, 5, -1, -1, -5, -5, 0},
                },
                .material = 2,
                .unk32 = 1,
            },
            .dpSplash = {5, 5, 5, 100, 5, 0},
        },
        {
            .hp = 200,
            .actions = {
                {0},
                {.index = 1},
                {.index = 2},
                {.index = 3},
            },
            .armor = {
                .equip = {
                    .id           = 175,
                    .subId        = 49,
                    .category     = 4,
                    .strength     = 1,
                    .intelligence = 12,
                    .currentDp    = 4050,
                    .maxDp        = 4050,
                    .affinities   = {2, 5, 5, -1, -1, -5, -5, 0},
                },
                .material = 2,
                .unk32    = 1,
            },
            .dpSplash = {0, 0, 0, 5, 100, 0},
        },
        {
            .actions = {
                {0},
                {.index = 1},
                {.index = 2},
                {.index = 3},
            },
        },
    },
};

#pragma vsstring(end)

extern int D_800F1874;
extern int D_800F18F4;
extern int vs_field_isFieldRenderingEnabled;
extern int vs_field_isInteractionPaused;
extern int vs_battle_execMode;
extern void* vs_battle_actionState;

static void func_800F9818(void)
{
    int i;
    int var_v0;

    for (i = 0; i < 256; ++i) {
        var_v0 = i;
        if (i < 0) {
            var_v0 = i + 7;
        }
        if (vs_main_actionsLearned[var_v0 >> 3] & (0x80 >> (i - ((var_v0 >> 3) * 8)))) {
            vs_main_actions[i].unlocked = 1;
        } else {
            vs_main_actions[i].unlocked = 0;
        }
    }
}

static void _loadSystemDat(void)
{
    RECT rect;
    RECT* p_hdr;
    System_dat_h* buf;

    buf = (System_dat_h*)vs_main_allocHeapR(VS_SYSTEM_DAT_SIZE);
    vs_main_diskLoadAsset(VS_SYSTEM_DAT_ASSET, VS_SYSTEM_DAT_SIZE, buf);

    p_hdr = (void*)buf + buf->image0Offset;
    setRECT(&rect, p_hdr->x, p_hdr->y, p_hdr->w, p_hdr->h);
    pc_texture_upload(&rect, (u_long*)p_hdr + 2);

    p_hdr = (void*)buf + buf->image1Offset;
    setRECT(&rect, p_hdr->x, p_hdr->y, p_hdr->w, p_hdr->h);
    pc_texture_upload(&rect, (u_long*)p_hdr + 2);

    p_hdr = (void*)buf + buf->paletteOffset;
    vs_main_loadClut((u_short*)p_hdr + 2, 0xF, 0, p_hdr->x);

    p_hdr = (RECT*)((signed char*)buf + buf->image2Offset);
    setRECT(&rect, p_hdr->x, p_hdr->y, p_hdr->w, p_hdr->h);
    pc_texture_upload(&rect, (u_long*)p_hdr + 2);

    p_hdr = (void*)buf + buf->image3Offset;
    setRECT(&rect, p_hdr->x, p_hdr->y, p_hdr->w, p_hdr->h);
    pc_texture_upload(&rect, (u_long*)p_hdr + 2);

    p_hdr = (void*)buf + buf->image4Offset;
    setRECT(&rect, p_hdr->x, p_hdr->y, p_hdr->w, p_hdr->h);
    pc_texture_upload(&rect, (u_long*)p_hdr + 2);

    p_hdr = (void*)buf + buf->fixedImageOffset;
    setRECT(&rect, 0x300, 0xF0, p_hdr->x, p_hdr->y);
    pc_texture_upload(&rect, (u_long*)p_hdr + 1);

    vs_menu_frameworkInitGameInterface((void*)buf + buf->interfaceDataOffset);
    vs_main_freeHeapR(buf);
}

static void func_800F9AB0(void) { }

static int func_800F9AB8(void) { return vs_battle_getEmptyObjectDataSlot(); }

void vs_battle_setHudBattleMode(int);

static void vs_actors_restoreAshleyRuntimeState(void)
{
    int j;
    int i;
    vs_battle_actor2* temp_s0 = vs_battle_actorStats(vs_battle_characterState);
    vs_state_AshleyStatsSnapshot* s1 = &vs_state_ashleySnapshot.stats;

    temp_s0->currentHP = s1->currentHP;
    temp_s0->maxHP = s1->maxHP;
    temp_s0->currentMP = s1->currentMP;
    temp_s0->maxMP = s1->maxMP;
    temp_s0->strength = s1->strength;
    temp_s0->totalStrength = s1->totalStrength;
    temp_s0->intelligence = s1->intelligence;
    temp_s0->totalIntelligence = s1->totalIntelligence;
    temp_s0->agility = s1->agility;
    temp_s0->totalAgility = s1->totalAgility;
    temp_s0->risk = s1->risk;
    temp_s0->actionRecoveryTimer = s1->flags;

    vs_battle_inflictActorStatuses(s1->statuses, temp_s0);

    for (i = 0; i < 8; ++i) {
        temp_s0->statusTimers[i] = s1->statusTimers[i];
    }

    for (i = 0; i < 6; ++i) {
        temp_s0->limbs[i].hp = s1->limbs[i].hp;
        temp_s0->limbs[i].maxHp = s1->limbs[i].maxHp;

        for (j = 0; j < 4; ++j) {
            temp_s0->limbs[i].types[j] = s1->limbs[i].types[j];
        }

        for (j = 0; j < 8; ++j) {
            temp_s0->limbs[i].affinities[j] = s1->limbs[i].affinities[j];
        }
    }

    vs_battle_characterState->weaponDrawn = s1->weaponDrawn;

    if (s1->weaponDrawn & 1) {
        vs_actors_setActorWeaponDrawn(0, 1, 2);
        vs_battle_setHudBattleMode(1);
    }

    vs_state_ashleySnapshot.stats.isPending = 0;
    vs_battle_cameraCurrentSpherical.delta.pitch = s1->cameraPitch;
    vs_battle_cameraCurrentSpherical.initialDistance = s1->cameraDistance;
}

static void vs_actors_spawnAshleyWithEquipment(void)
{
    int i;
    int bladeIndex;
    int shieldIndex;
    int j;
    int shieldWepId;
    int bladeWepId;
    int bladeMaterial;
    int shieldMaterial;

    vs_battle_objectData_flags sp20;

    sp20.unk0_0 = 4;
    sp20.unk0_16 = 2;
    sp20.unk0_8 = 0;
    sp20.unk0_24 = 128;

    bladeWepId = 0;
    bladeIndex = 0;

    for (i = 0; i < VS_INVENTORY_WEAPONS; ++i) {
        if (vs_main_inventory.weapons[i].isEquipped != 0) {
            bladeIndex = i + 1;
            bladeWepId =
                vs_main_inventory.blades[vs_main_inventory.weapons[i].blade - 1].wepId;
            bladeMaterial =
                vs_main_inventory.blades[vs_main_inventory.weapons[i].blade - 1].material;
        }
    }

    shieldWepId = 0;
    shieldIndex = 0;

    for (i = 0; i < VS_INVENTORY_SHIELDS; ++i) {
        if (vs_main_inventory.shields[i].isEquipped != 0) {
            shieldIndex = i + 1;
            shieldWepId = vs_main_inventory.shields[i].base.wepId;
            shieldMaterial = vs_main_inventory.shields[i].base.material;
        }
    }

    vs_battle_characterState = vs_actors_createActorWithEquipment(
        0, 0, bladeWepId, bladeMaterial, shieldWepId, shieldMaterial, &sp20, 0);

    vs_actors_initializeActorFromTemplate(0, &vs_actors_ashleyInitialLoadout, 0x10, 0, 0x80, 0);
    if (bladeIndex != 0) {
        vs_battle_applyWeapon(&vs_battle_actorStats(vs_battle_characterState)->weapon,
            &vs_main_inventory.weapons[bladeIndex - 1]);
    } else {
        vs_battle_applyWeapon(&vs_battle_actorStats(vs_battle_characterState)->weapon, NULL);
    }

    vs_battle_actorStats(vs_battle_characterState)->currentRange =
        vs_battle_actorStats(vs_battle_characterState)->weapon.range.range
        + vs_battle_actorStats(vs_battle_characterState)->reach;
    vs_battle_actorStats(vs_battle_characterState)->unk39 =
        vs_battle_actorStats(vs_battle_characterState)->weapon.range.unk1
        + vs_battle_actorStats(vs_battle_characterState)->reach;
    vs_battle_actorStats(vs_battle_characterState)->unk3A =
        vs_battle_actorStats(vs_battle_characterState)->weapon.range.unk2
        + vs_battle_actorStats(vs_battle_characterState)->reach;
    vs_battle_actorStats(vs_battle_characterState)->currentAttackShapeAngle =
        vs_battle_actorStats(vs_battle_characterState)->weapon.range.attackShapeAngle;
    vs_battle_actorStats(vs_battle_characterState)->unk3B_0 = 1;

    if (shieldIndex != 0) {
        vs_battle_applyShield(&vs_battle_actorStats(vs_battle_characterState)->shield,
            &vs_main_inventory.shields[shieldIndex - 1]);
    } else {
        vs_battle_applyShield(&vs_battle_actorStats(vs_battle_characterState)->shield, NULL);
    }

    for (i = 0; i < 6; ++i) {
        vs_battle_applyArmor(
            &vs_battle_actorStats(vs_battle_characterState)->limbs[i].armor, NULL);

        for (j = 0; j < VS_INVENTORY_ARMOR; ++j) {
            if (vs_main_inventory.armor[j].limb == i + 1) {
                vs_battle_applyArmor(
                    &vs_battle_actorStats(vs_battle_characterState)->limbs[i].armor,
                    &vs_main_inventory.armor[j]);
            }
        }
    }

    vs_battle_applyAccessory(&vs_battle_actorStats(vs_battle_characterState)->accessory, NULL);

    for (i = 0; i < VS_INVENTORY_ARMOR; ++i) {
        if (vs_main_inventory.armor[i].limb == 7) {
            vs_battle_applyAccessory(&vs_battle_actorStats(vs_battle_characterState)->accessory,
                &vs_main_inventory.armor[i]);
        }
    }

    vs_battle_nop0(vs_battle_actorStats(vs_battle_characterState));

    if (vs_state_ashleySnapshot.stats.isPending != 0) {
        vs_actors_restoreAshleyRuntimeState();
    }

    func_800F9AB0();

    while (func_800F9AB8() != 0) {
        vs_battle_processObjectDataQueue();
        vs_main_gametimeUpdate(0);
    }
}

static void _initTransitionState(void)
{
    vs_battle_screenTransitionAlpha = 255;
}

void vs_boot_initializeGameplayOverlay(int startState __attribute__((unused)))
{
    int _0[2];
    RECT rect;
    VECTOR vector;
    int _1[6];
    int i;

    rect = (RECT) { 0, 0, 0x400, 0x200 };
    vector = (VECTOR) { 0x71C, 0x71C, 0x71C };

    vs_main_resetSound();
    vs_main_initHeap();
    vs_render_legacyPrimitiveBuffers[1] = 0;
    vs_render_legacyPrimitiveBuffers[0] = NULL;
    vs_render_legacyOrderingTables[0] = vs_main_allocHeap(0x2088);
    vs_render_legacyOrderingTables[1] = vs_main_allocHeap(0x2088);
    vs_main_clutInit();
    _initTransitionState();
    func_8007D3F8();
    _initScriptFunctionTable();
    vs_effects_initEffectRuntime();
    func_800FA6B8();
    func_800FA7B0();
    vs_render_initializeTexturePages();
    _loadSystemDat();
    func_800E6EAC();
    vs_main_resetPadAct();
    func_800F9818();
    _zoneContext.currentSceneId = 0;
    _zoneContext.unk38 = 0;
    _zoneContext.mapId = 0;
    _zoneContext.zndId = 0;
    _zoneContext.zudDiscRequest = 0;
    _zoneContext.mpdCdFile = NULL;
    _zoneContext.zndCdFile = NULL;
    _zoneContext.mpdData = NULL;
    _zoneContext.zndData = NULL;
    _zoneContext.musicSlot = 0;
    _zoneContext.musicId = 0;
    _zoneContext.unk30 = 1;
    _zoneContext.loadedZudIndexPlusOne = 0;
    vs_field_pendingDestinationDoor = vs_state_savedEntryDoor;
    vs_battle_screenTransitionEffect = 0;
    vs_battle_screenTransitionStep = 4;
    vs_battle_screenTransitionSpeed = 8;
    vs_battle_screenTransitionWipeAngle = 0xC00;
    vs_field_isInteractionPaused = 0;
    _lootListHead = NULL;
    D_800F1874 = 0;
    vs_battle_execMode = 0;
    vs_gametime_tickspeed = 2;
    vs_main_projectionDistance = 0x200;
    vs_main_nearClip = 0x40;
    vs_state_sceneTimer.mode = 0;
    vs_state_sceneTimer.hours = 0;
    vs_state_sceneTimer.minutes = 0;
    vs_state_sceneTimer.seconds = 0;
    vs_state_sceneTimer.frames = 0;
    _zoneContext.currentSceneId = vs_state_savedEntryDoor.unk6_0;
#ifdef ROOD_PC
    /* A new game/card load starts a new difficulty session. Existing room
     * records are vanilla-scale, including saves made with difficulty on. */
    {
        extern void pc_difficulty_begin_scene(int);
        pc_difficulty_begin_scene((unsigned char)vs_main_stateFlags.clearCount);
    }
#endif
    vs_battle_cameraTransition = NULL;
    vs_field_resetCameraToAshley();
    vs_view.camera.farClip = 0x1000;
    vs_battle_cameraCurrentSpherical.delta.pitch = 0x800;
    vs_battle_cameraCurrentSpherical.values.yaw = 0x800;
    vs_battle_cameraCurrentSpherical.values.pitch = -0x180;
    vs_battle_cameraCurrentSpherical.initialDistance = 0x600;
    vs_battle_cameraCurrentSpherical.values.distance = 0x600;
    vs_battle_cameraCurrentSpherical.delta.yaw = 0;
    vs_battle_cameraCurrentSpherical.delta.distance = 0;
    vs_battle_cameraCurrentSpherical.delta.mode = 1;
    vs_battle_cameraCurrentSpherical.unk24 = 0;

    vs_actors_setRoomActorScale(&vector);

    for (i = 0; i < 16; ++i) {
        vs_battle_actors[i] = NULL;
    }

    vs_actors_spawnAshleyWithEquipment();
    vs_battle_actionState = vs_main_allocHeapR(0x2C10);
    vs_main_bzero(vs_battle_actionState, 0x2C10);
    vs_field_isFieldRenderingEnabled = 1;
    D_800F18F4 = 0;
    vs_render_configureFieldDisplay(0x140, 0xF0, vs_main_projectionDistance, 0, 0, 0);
}

static void func_800FA6B8(void)
{
    vs_main_bzero(D_800F1CE0, 0x20);
    vs_main_bzero(&vs_battle_roomData, sizeof vs_battle_roomData);
    vs_main_bzero(&vs_field_entranceDoorRecord, sizeof vs_field_entranceDoorRecord);
    vs_main_bzero(&vs_battle_menu9CursorMemory, sizeof vs_battle_menu9CursorMemory);
    vs_main_bzero(&vs_battle_manualDisplayState, sizeof vs_battle_manualDisplayState);
    vs_field_roomPalettes = vs_main_allocHeap(0x800);
    vs_battle_floatingLabels = vs_main_allocHeap(sizeof *vs_battle_floatingLabels);
    vs_battle_placedLabelPositions = vs_main_allocHeap(0x80);
    vs_battle_doorEntered = -1;
    vs_field_areRoomUpdatesPaused = 0;
    vs_field_isRoomTintActive = 0;
    vs_battle_submenuState = 0;
    vs_battle_sceneBuffer = NULL;
    vs_field_isMinimapVisible = 1;
    vs_field_minimapSlideFrame = 8;
    vs_field_initializeRoomBackground();
    vs_field_resetGimmickAnimationQueue();
    vs_field_setRoomBackgroundColors(D_800F1CE0);
}
