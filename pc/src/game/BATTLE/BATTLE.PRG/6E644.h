#pragma once
#include "146C.h"

/* An effect's file: its id in the asset catalog (asset_ids.h) and its bytes. */
typedef struct {
    u_short asset;
    u_short size;
} _loadFileContext;

typedef struct {
    u_short effectId;
    char count;
    char otherCount;
    u_short sourceType;
    short sourceColorPreset;
    union {
        char u8[2];
        short s16;
    } sourceValueLow;
    union {
        char u8[2];
        short s16;
    } sourceValueHigh;
    short sourcePositionZ;
    short sourcePositionPad;
    short firstTargetType;
    short firstTargetColorPreset;
    union {
        char u8[2];
        u_short u16;
    } firstTargetValueLow;
    union {
        char u8[2];
        u_short u16;
    } firstTargetValueHigh;
    short firstTargetPositionZ;
    short firstTargetPositionPad;
    int remainingTargets[45];
    char others[16];
    SVECTOR position;
} func_800CF0E8_t;

typedef struct func_800D4910_t func_800D4910_t;

typedef int (*effectExec)(func_800D4910_t*, u_int, int);

struct func_800D4910_t {
    struct func_800D4910_t* next;
    effectExec renderer;
    void* state;
};

void vs_effects_acquireParticlePool(int);
void vs_effects_setEffectTextureLoadState(int);
#ifdef ROOD_PC
/* The host passes the particle list (the PS1 wrapper forwards its $a0). */
void vs_effects_drawAnimatedSpriteParticles(void* particles);
#else
void vs_effects_drawAnimatedSpriteParticles(void);
#endif
void vs_effects_initializeEffectResources(void);
void vs_effects_updateParticleGravityAndDrag(void);
void vs_battle_configurePlg(int asset, int entryPointCount);
void vs_battle_setEffectExec(effectExec arg0, int arg1);
void vs_effects_setEffectTextureAssetCount(int arg0);
void vs_battle_setPlgLoadState(int);
void vs_battle_configureEffectFbLoad(
    int lba, int size, int suffix, int isClut, int index);
void vs_battle_aiUpdateRouteGateAvailability(void);
int vs_battle_aiRebuildActorActionPlans(void*);
void vs_battle_aiSetActorNavigationOverride(int, int, int);
void vs_battle_aiReleaseAiDestinationTile(int, int, int, int);
int vs_battle_aiActorNavigationOverrideStatus(void);
void vs_battle_aiResolveAiLinkedActors(void);
void vs_battle_aiInitializeRoomNavigation(void);
struct vs_battle_actor;
int vs_battle_aiCreateActorAiState(struct vs_battle_actor*, int);
short vs_battle_aiPackActorAiPersistenceFlags(int);
void vs_battle_aiReleaseIdleActorReservation(int);
void vs_battle_aiMarkAiTileDynamicObstacle(int, int);
void vs_battle_aiInitializeActorAiExtensionHook(void);
void vs_battle_aiFreeRoomAiState(void);
void vs_battle_aiFreeActorAiState(vs_battle_actor*);
void vs_battle_aiClearActorAiLinksAndPlan(int);
int vs_core_elapsedFrameCounterTicks(void);
void vs_battle_aiRunActorAiUpdateStages(void);
void vs_battle_aiUpdateActorNavigationOverrides(void);
int vs_battle_loadEffPurge(void);

extern int vs_effects_purgeOverlayLoaded;
extern void* vs_battle_pfileBuf;
extern _loadFileContext vs_battle_pFileLoadContext;
extern func_800CF0E8_t vs_effects_actionRequest;
