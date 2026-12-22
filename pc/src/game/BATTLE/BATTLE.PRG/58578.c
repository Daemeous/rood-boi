#include "common.h"
#include "146C.h"
#include "30DB0.h"
#include "58578.h"
#include "573B8.h"
#include "5BF94.h"
#include "target_block.h"
#include "../../SLUS_010.40/main.h"
#include <memory.h>
#include <stddef.h>
#include <inline_c.h>
#include "pc/src/psx_types.h"
#ifdef ROOD_PC
#include "pc/src/classic/classic_hook.h"
#include "pc/src/widescreen.h"
#endif

typedef struct {
    u_short position[3];
    u_char unk6;
    u_char unk7;
    u_char unk8;
    u_char actorId;
    signed char limb;
    char unkB[0xD];
} func_800C4650_t;

typedef struct {
    SVECTOR transformInput;
    SVECTOR localPoint;
    short origin[4];
    short inverseExtents[4];
} func_800C0FA8_t2;

int vs_battle_isPointInTargetEllipsoid(func_800C1564_t* arg0, u_short* arg1);
int vs_battle_isPointInTargetCone(func_800C1564_t* arg0, u_short* arg1, int arg2);
int vs_battle_isPointInTargetPrism(func_800C1564_t* arg0, u_short* arg1, int arg2);
void vs_battle_drawSphereTargetLabel(D_800EB9B8_unk990* arg0);
void vs_battle_updateSphereTargetLabels(void);
void vs_battle_buildSphereWireframe(int type);
void vs_render_loadFrameViewMatrix(void);
MATRIX* vs_battle_buildSphereVolumeTransform(u_char* scale, int angle);
void vs_battle_drawSphereVolumeWireframe(func_800C1564_t* shape, int color);
int vs_battle_appendSphereArcVertices(int phase, int segments, int index);
int vs_battle_appendSphereConeVertices(int step, int radius, int index);

/* The battle menu's data block vs_battle_areaMapAndTargetSphereTables (1264 bytes) and the target sphere's tables in it: the area map's reciprocals (130 words), then the sphere's
 * basis words (D_800EA234, 72 shorts, +0x104), its vertices (D_800EA2C4, 186 shorts, +0x194, negated in place by the wireframe interpreter), the command
 * starts of each shape (52 bytes, +0x308) and the wireframe commands (218 words, +0x33C). One object, the old labels are offsets into it. */
extern u_short vs_battle_areaMapAndTargetSphereTables[632];
extern int vs_battle_positionCursorSpriteOffsets[5]; /* index = marker part + 2 * set, three parts a set */
extern int vs_battle_positionCursorSpriteSizes[5];
extern int vs_battle_positionCursorSpriteTexCoords[5];
extern u_char vs_battle_positionCursorBlinkFrame;

extern D_800EB9B8_t* vs_battle_targetSphere;

void vs_battle_drawSphere(void);

void vs_battle_buildTargetVolumeTestTransform(func_800C1564_t* arg0, func_800C0FA8_t2* arg1, MATRIX* arg2);

int vs_battle_isPointInTargetEllipsoid(func_800C1564_t* arg0, u_short* arg1);

int vs_battle_isPointInTargetCylinder(func_800C1564_t* arg0, u_short* arg1, int arg2);

int vs_battle_isPointInTargetCone(func_800C1564_t* arg0, u_short* arg1, int arg2);

int vs_battle_isPointInTargetPrism(func_800C1564_t* shape, u_short* position, int angled);

int vs_battle_isPointInTargetVolume(func_800C1564_t* arg0, u_short* arg1);

void vs_battle_setSphereTargets(int arg0, void* arg1, int arg2);

void vs_battle_clearSphereTargetCount(void);

void vs_battle_drawRightTargetLabelLink(int x0, int x1, int count);

void vs_battle_drawLeftTargetLabelLink(int x0, int x1, int count);

int vs_battle_areTargetLabelsSettled(void);

extern u_char vs_battle_targetColumnTopOffset;

void vs_battle_drawSphereTargetLabel(D_800EB9B8_unk990* arg0);

void vs_battle_updateSphereTargetLabels(void);

int vs_battle_appendSphereCircleVertices(int angle, int index);

int vs_battle_appendSphereConeVertices(int step, int radius, int index);

void vs_battle_buildSphereWireframe(int type);

void* vs_battle_buildSphereCameraBasis(void);

void vs_battle_drawSpherePositionCursor(SVECTOR* position, int arg1);

int _getCollisionMapDimensions(int arg0);
int vs_field_measureTileStack(int x, int z, int* offset);
int vs_field_findTopGimmickAtTile(int, int, int);
int vs_field_floorAndCeilingHeightsAt(int x, int z);

void vs_battle_cacheSphereTerrainRow(u_short* position, u_int row);

INCLUDE_RODATA("build/src/BATTLE/BATTLE.PRG/nonmatchings/58578", vs_battle_limbNameAccessory);
