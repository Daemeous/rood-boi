#include "common.h"
#include "146C.h"
#include "4A0A8.h"
#include "573B8.h"
#include "58578.h"
#include "target_block.h"
#include "pc/src/game/SLUS_010.40/main.h"
#include "build/src/include/lbas.h"

extern u_char vs_event_opcodeSizes[256]; /* the size of each event opcode, by opcode byte */
extern int (*const _opcodeFunctionTable[])(u_char*, short);
/* Where a jumping opcode handler sends the script (game/battle/event_jump.zig): the handlers return an int, which cannot hold an address; read in the same step. */
u_char* vs_event_jumpTarget;
/* The opcodes the running event passed over because their actor isn't there (game/battle/script_actors.zig). */
int vs_event_absentActorOps;
/* The room's actors whose model did not load (game/battle/process_object_data_queue.zig lost, vs_actors_spawnRoomEnemy.zig), since
 * the room loaded: the player is told, and doors barred with none of its enemies left open (game/battle/script_actors.zig lostActors). */
int vs_actors_lostRoomActors;
/* Whether the player was told this room lost one (game/battle/script_actors.zig lostActors). */
int vs_actors_lostRoomTold;
extern unsigned char vs_event_scriptControlledActors[17];
extern vs_main_DiscRead vs_event_eventFileDiscRequest;
extern vs_main_AssetFile vs_event_eventFileDiscLocation;

/* Work shared by the targeting sphere's vertex builders and drawer. */
typedef struct {
    union {
        short flat[12];
        short circle[3][3];
        short curved[3][4];
    } basis;
    short sine[40];
    struct {
        unsigned char kind, reserved;
        short angle;
        unsigned char extents[4];
        short position[4];
    } volumes[2];
    MATRIX scaled;
    short cameraBasis[3][4];
} vs_battle_sphere_workspace;
_Static_assert(sizeof(((vs_battle_sphere_workspace*)0)->volumes[0]) == sizeof(func_800C1564_t),
    "target sphere workspace volume layout");
vs_battle_sphere_workspace vs_battle_targetSphereWorkspace;

extern D_800EB9B8_t* vs_battle_targetSphere;
extern u_char vs_battle_reuseSphereVolumes;

extern void vs_actors_resetActorMovement(int);
void vs_actors_playActorAnimation(int, int, int, int);
extern void vs_core_memoryFreeLiveFromHighEnd(void);
int vs_event_opcodeSize(u_char*);
void vs_event_resetCutsceneActorsToIdle(void);

short vs_event_executeScriptThread(u_char** arg0, short arg1);

void vs_event_releaseScriptActorControl(void);

short vs_battle_getShort(u_char* arg0);

int vs_event_opcodeSize(u_char* arg0);

int vs_event_resolveScriptActorReference(u_short arg0);

extern signed char vs_event_customEasingCurves[][2];

int vs_event_evaluateInterpolationCurve(short mode, short frame, short duration);

void vs_event_queueEventScriptLoad(int arg0, void* arg1);

void vs_event_resetCutsceneActorsToIdle(void);

/* PC: copy halfwords until the remaining size is a multiple of 8, then hand
 * the rest to vs_battle_memcpy. */
void vs_battle_copyAligned(void* dst, const void* src, int numBytes);


/* PC: copy 8 bytes per step as halfwords until the source reaches its end.
 * Like the original do-while, a zero size would not terminate. */
void vs_battle_memcpy(void* dst, const void* src, int numBytes);



void vs_battle_playSfx10(void);

void vs_battle_playInvalidSfx(void);

void vs_battle_playMenuLeaveSfx(void);

void vs_battle_playMenuSelectSfx(void);

void vs_battle_playMenuChangeSfx(void);


void vs_battle_rMemzero(void*, int);

void vs_battle_initializeSphereState(void);

void vs_battle_freeTargetSphereState(void);

void vs_battle_setSphereVolumes(func_800C1564_t* arg0, func_800C1564_t* arg1, u_char arg2, void* arg3);

void vs_battle_clearPrimarySphereVolume(void);

void vs_battle_setSecondarySphereVolume(func_800C1564_t* arg0);

void vs_battle_clearSecondarySphereVolume(void);


int vs_battle_appendSphereArcVertices(int phase, int segments, int index);

MATRIX* vs_battle_buildSphereVolumeTransform(u_char* scale, int angle);

extern u_char vs_core_mathArcTangentTable[516];

void vs_battle_drawSphereWireLine(SVECTOR* start, SVECTOR* end, u_int color, int intensity);

/* Declared for the Zig's c module (the C bodies that declared them are gone). */
extern void pc_unimplemented(const char*);
extern void pc_require_native_callback(const void*, const char*, unsigned);
