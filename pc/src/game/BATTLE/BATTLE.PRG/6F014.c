#include "common.h"
#include "3A1A0.h"
#include "4A0A8.h"
#include "5BF94.h"
#include "6E644.h"
#include "pc/src/game/SLUS_010.40/32154.h"
#include "pc/src/game/SLUS_010.40/main.h"
#include "build/src/include/lbas.h"
#include <abs.h>
#include <stdlib.h>
#include "pc/src/psx_types.h"
#include "ai_state.h"

struct func_800D4910_t;

typedef struct {
    int assetCount;
    _loadFileContext loadContexts[8];
    u_short slots[8];
    u_short isClut[8];
} vs_effects_TextureLoadList;

typedef struct {
    short tableCount;
    u_short dataOffset;
    int tableOffsets[0];
} pFileBlock1;

typedef struct {
    int animationCount;
    u_char data[0];
} pFileBlock2;

typedef struct {
    int meta;
    u_char data[0];
} p_file_t;

void vs_effects_setParticleGravity(VECTOR*);
void vs_effects_setParticleDrag(int*);
void vs_effects_selectEffectResourceContext(int arg0);
void vs_effects_setEffectTextureLoadState(int);
void vs_battle_setPlgLoadState(int);
void vs_effects_bindEffectPackageBlocks(p_file_t* arg0);
void vs_battle_aiDisengageActor(vs_battle_aiState*);
void vs_battle_aiTryEngageActor(vs_battle_aiState*);
int vs_battle_previewActionAgainstLimb(int, int, int, int, void*);
int vs_battle_previewActionAgainstActor(int, int, int, int, SVECTOR*, SVECTOR*, void*);
int vs_field_collectMovingPlatformPositions(func_8008D2C0_t*);
short vs_field_floorHeightAt(int, int);
int vs_battle_aiIsActionCooldownReady(vs_battle_aiState*, func_800E78F4_t2*);
void vs_battle_aiApplyActionRelationshipChanges(func_800DEEA4_t*);
struct actionStatSnapshot;
void vs_battle_aiApplySimulatedActionResults(struct actionStatSnapshot*);
void vs_battle_aiIssueActorCommand(vs_battle_aiState*, int);
struct vs_battle_aiState;
int vs_battle_aiCanFlyInDirection(struct vs_battle_aiState*, int);
struct vs_battle_aiState;
int vs_battle_aiUpdateFlightGroundTransition(struct vs_battle_aiState*, int, int);
void vs_battle_aiRecoverMovement(vs_battle_aiState*);
void vs_battle_aiResolveDirectionalMovement(vs_battle_aiState*, int, int);
int vs_field_groundHeightAtTile(int, int);
int vs_battle_aiPickArmedReaction(vs_battle_aiState*, int*, int*);
void vs_battle_aiBeginAlternateTerrainMovement(vs_battle_aiState*);
void vs_battle_aiRememberAiActionTarget(vs_battle_aiState*);
void vs_battle_aiForgetAiActionTarget(vs_battle_aiState* arg0);
void vs_battle_aiFloodFillAiTerrainHeights(int, int, int);
void vs_battle_aiReleaseActorAiReservations(vs_battle_aiState*);
int vs_battle_aiUpdateBossRadialRetreat(vs_battle_aiState*);
void vs_battle_aiUpdateBossOrbitTracking(vs_battle_aiState*);

/* The default effect package: a P-file chain of 9 blocks (0x10000 to 0xB0000, 20988 bytes) and its end marker, 20992 bytes (read by the block walk, so its
 * words are file data: bytes of tables, never pointers). */
extern u_char vs_effects_emptyPackage[20992];
extern D_800F16EC_t vs_battle_aiDirectionDeltas[8];
extern int vs_effects_curveSamples[];
extern char vs_effects_secondaryRequest[232];
extern int vs_effects_textureLoadIndex;
extern vs_effects_TextureLoadList vs_effects_textureLoads;
extern u_int vs_effects_textureLoadState;
extern vs_main_DiscRead vs_effects_resourceReadSlot;
/* EFFPURGE's or an effect plug-in's load under way (load_eff_purge.zig, vs_effects_updateEffectPluginLoading.zig): their code is
 * linked natively, so no file is read; the load ends at its next step, where the original found its read done. */
int vs_effects_moduleLoadPending;
extern void pc_unimplemented(const char*);
extern u_int _plgLoadState;
extern int _plgLoadAsset; /* the effect plug-in's file (vs_battle_configurePlg) */
extern u_long* vs_effects_textureLoadBuffer;
extern int _plgEntryPointCount;
extern effectExec vs_effects_rendererTableAlias[];
/* Defined here with vs_effects_actionPackage: the two contexts mix words with pointers, so they cannot be LP64 imports. */
D_800F569C_t vs_effects_secondaryPackage;
D_800F569C_t vs_effects_actionPackage;
extern int vs_effects_loadedTextureSlots;
extern vs_battle_aiState* vs_battle_aiActorAiStates[];
extern u_short (*vs_battle_aiTileFlagMap)[32];
extern D_800F58BC_t* vs_battle_aiRoomAiState;
extern u_short (*vs_battle_roomNavigationFloorHeights)[32];
extern func_800DEEA4_t* vs_battle_aiPlanningWorkspace;
extern D_800F5910_t* vs_battle_roomNavigationRouteGates;
extern int vs_battle_aiOrbitAngularVelocity;
extern int vs_battle_aiOrbitHeightOffset;
extern D_800F5920_t* vs_battle_aiArenaOrbit;

void vs_effects_initializeEffectResources(void);

void vs_effects_selectEffectResourceContext(int arg0);

extern D_800F569C_t* vs_effects_savedPackage;

void vs_effects_saveEffectResourceContext(void);

void vs_effects_restoreEffectResourceContext(void);


void vs_effects_updateParticleGravityAndDrag(void);











int vs_battle_loadEffPurge(void);

int vs_effects_loadEffectPackage(void);

void vs_effects_releaseEffectPackageResources(void);

int vs_effects_updateEffectTextureLoading(void);

int vs_effects_updateEffectPluginLoading(void);

void vs_effects_setEffectTextureLoadState(int arg0);

void vs_battle_setPlgLoadState(int arg0);

void vs_effects_bindEffectPackageBlocks(p_file_t* arg0);

