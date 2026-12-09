#pragma once
#include "58578.h"

/* The battle menu's block (vs_battle_targetSphere, one heap block): the target shapes and the cursor, the grid of the map
 * screen, the rows of the item and target lists. Every file that reaches into it shares this one definition. */

typedef struct {
    short xyz[3], flags;
} menuCircleVertex;

/* A target-list source row (the battle's list of candidates). */
typedef struct {
    int positionXY;
    int positionZAndPad;
    u_char kind;
    u_char actorId;
    u_char limb;
    u_char effect;
    u_short previewAmount;
    u_short hitChance;
    u_int removedStatuses;
    u_char actionKind;
    u_char damageType;
    u_char affinity;
    u_char enemyClass;
} func_800C5798_t;

typedef union {
    SVECTOR vec;
    int words[2];
} func_800C4794_t;

/* One drawn row of the list (D_800EB9B8_t.labels). */
typedef struct {
    char state;
    char selected;
    char gradient;
    char pulsePhase;
    short screenX;
    char offsetY;
    char fade;
    func_800C4794_t worldPosition;
    char* limbName;
} D_800EB9B8_unk990;

typedef struct {
    func_800C1564_t volumes[2];
    short depth;
    short cameraYaw;
    short wirePhaseA;
    short wirePhaseB;
    short wirePhaseC;
    short wireShape;
    char targetCount;
    char selectedTarget;
    char areaTargetCount;
    char highlightedActor;
    char highlightedPulseSlot;
    char highlightsAllTargets;
    short vertexCount;
    int highlightTint;
    func_800C4794_t cursorOffset;
    func_800C5798_t* targetList0; /* the rows (vs_battle_setSphereTargets's argument, vs_battle_initTargetSelectionRow) */
    func_800C5798_t* targetList1; /* the triggers (vs_battle_setSphereVolumes's argument) */
    menuCircleVertex points[297]; /* the target shapes' points (8 bytes each); the PS1's 0x48..0x990 */
    D_800EB9B8_unk990 labels[24];
    char spans[0x3800]; /* the map screen: 224 rows of 32 x-coordinates (span pairs) */
    int cellValues[81];
    char outlines[0x604];
    u_char cellKinds[81];
} D_800EB9B8_t;
