/* Native translations of the room navigation setup in BATTLE/7E05C.s. */
#include "psx_types.h"
#include "game_heap.h" /* (the heap blocks navigation_grid.zig takes: their kinds) */
extern void vs_main_freeHeapR(void*);
extern void vs_core_memoryClearAlignedWords(void*, unsigned);
extern void vs_battle_aiBuildAiSpecialTerrainHeights(void);
extern void vs_battle_aiUpdateRouteGateAvailability(void);
extern void* vs_field_roomAuxiliaryData(void); /* 146C.c: the room's section 6 */
extern unsigned _getCollisionMapDimensions(int);
extern short vs_field_roomFlightCeilingParameter(void);
extern unsigned* vs_field_collisionCellAt(unsigned, unsigned, int);
extern unsigned short* vs_field_findRoomTriggerAtTile(unsigned, unsigned, int);
extern int vs_field_floorHeightAt(int, int);
/* The navigation record's pointers (real pointers: the decomp's BATTLE units declare them so too). */
extern unsigned char *vs_battle_roomExitLinks, *vs_battle_roomNavigationOccupancy, *vs_battle_roomNavigationSettings;
extern unsigned short (*vs_battle_roomNavigationPatrolRoutes)[8];
extern unsigned short *vs_battle_roomNavigationWaypoints, *vs_battle_roomNavigationRouteGates;
extern unsigned short (*vs_battle_aiTileFlagMap)[32];
extern unsigned short (*vs_battle_roomNavigationFloorHeights)[32];
extern void pc_unimplemented(const char*);

int vs_battle_aiSampleAiTileGroundHeight(int x, int z);

void vs_battle_aiBuildAiTerrainHeightsWithWorkspace(void);

void vs_battle_aiInitializeRoomAiMap(void);


extern int vs_field_collectMovingPlatformPositions(void*);
/* 73C84.s: enable navigation links associated with active room exits.
 * Retain the register mutation across iterations, including variable shifts. */
void vs_battle_aiUpdateRouteGateAvailability(void);

