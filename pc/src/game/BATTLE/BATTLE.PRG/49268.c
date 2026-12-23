#include "common.h"
#include <rand.h>
#include <abs.h>
#include <inline_c.h>
#include "146C.h"
#include "3A1A0.h"
#include "44F14.h"
#include "../../SLUS_010.40/main.h"
#include "pc/src/psx_types.h"
#include "pc/src/native_model/native_model_formats.h"

/* actor_prepare.c: a loaded weapon's pose state by its names (the bone chain below reads this and nothing else of the record's pose). */
int pc_weapon_pose_state(const void* weapon, pc_nm_weapon_pose* pose);

extern struct {
    char prefix[0x1FD0];
    int scales[3];
    int pad1FDC; /* the 4th word of the last bone scale: 0x1FE0 bytes in all, up to vs_actors_roomActorScale */
} vs_actors_modelRenderContext;

typedef struct {
    char prefix[0x34];
    u_short tpage, clut;
    char pad38[0x14];
    SVECTOR translation, position;
    MATRIX* parent __attribute__((packed, aligned(4)));  /* a real pointer in the old parent and pad60 slots */
    MATRIX matrix;
    SVECTOR rotation;
    VECTOR scale;
    char* model __attribute__((packed, aligned(4)));  /* and in the tail padding: the overlay keeps its offsets */
} weaponTransformScratch;
/* (its pointers are the block's two pointer slots, which a save state names: scratch.h vs_xform_links_t) */
_Static_assert(__builtin_offsetof(weaponTransformScratch, parent) == __builtin_offsetof(vs_xform_links_t, parent) &&
    __builtin_offsetof(weaponTransformScratch, model) == __builtin_offsetof(vs_xform_links_t, model), "the block's pointer slots");
PSX_ASSERT_SIZE(weaponTransformScratch, 0xa4);
extern MATRIX vs_actors_skeletonPose[];
extern MATRIX vs_actors_skeletonRootMatrix;
void vs_core_mathBuildEulerRotationMatrixQuadrant(SVECTOR*, MATRIX*);
void vs_core_mathPremultiplyRotationMatrix(MATRIX*, MATRIX*);
void vs_core_mathScaleMatrixColumns(MATRIX*, VECTOR*);
int vs_render_projectModelVertices(void*, MATRIX*, int, void*);
void vs_render_drawModelGouraudPolygons(void*, void*, void*, void*);
void vs_render_drawModelGouraudPolygonsWithOverrides(void*, void*, void*, void*);
int vs_actors_anchorPoint(int, int, SVECTOR*, int);

void vs_actors_placeGimmick(D_800F45E0_t* object, MATRIX* camera);

typedef struct {
    char prefix[0x20];
    MATRIX matrix;
} weaponMatrix;
typedef struct {
    char prefix[0xA0];
    SVECTOR rotation;
} weaponRotation;
extern MATRIX vs_actors_skeletonPose[];
void vs_core_mathBuildEulerRotationMatrixQuadrant(SVECTOR*, MATRIX*);
void vs_core_mathPremultiplyRotationMatrix(MATRIX*, MATRIX*);
void vs_core_mathScaleMatrixColumns(MATRIX*, VECTOR*);
int vs_render_projectModelVertices(void*, MATRIX*, int, void*);
short vs_event_eventPlaybackState(void);
void vs_render_drawModelFlatPolygonsWithOverrides(void*, void*, void*, void*);
void vs_render_drawModelFlatPolygons(void*, void*, void*, void*);

void vs_actors_buildWeaponBoneChain(vs_battle_wepModels_t* weapon, MATRIX* source);

typedef struct {
    char prefix[0x4C];
    SVECTOR translation;
} boneTransformScratch;
extern MATRIX vs_actors_skeletonPose[];
void vs_core_mathPremultiplyRotationMatrix(MATRIX*, MATRIX*);
