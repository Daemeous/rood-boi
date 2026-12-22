#include "common.h"
#include <rand.h>
#include <abs.h>
#include <inline_c.h>
#include "146C.h"
#include "3A1A0.h"
#include "44F14.h"
#include "../../SLUS_010.40/main.h"
#include "pc/src/psx_types.h"

void vs_effects_roomWeatherStateOf(int*, int*);
int vs_field_findTopGimmickAtTile(int, int, int);
/* Returns the animation record's guest address as an int (40564.c). */
void* vs_actors_findActorAnimationHeader(D_800F4538_t*, u_char, u_short**);
void vs_actors_alignPoseRotationBranches(SVECTOR*, SVECTOR*, int);
void vs_actors_blendActorPose(D_800F4538_unkC54*, D_800F4538_unkC54*, int, int, int);

extern u_char vs_audio_objectSurfaceSoundIds[];
extern u_char vs_field_tileSurfaceIds[];

void vs_actors_textureOverlayMove(int index, u_char* arg);
void vs_field_applyGimmickInteractionCommand(D_800F4538_t* actor, int mode);
void vs_audio_playActorSoundPair(D_800F4538_t*, int, int);
int vs_actors_targetPoint(int, int, SVECTOR*, int);
void vs_audio_playActorSurfaceContactSound(int arg0, D_800F4538_t* arg1, int arg2);
void vs_actors_initializeActorAnimationPose(void*, void*);
int vs_effects_startEffectTrack(int);
int vs_actors_setTextureAnimation(int, int, int, int);
void vs_actors_animationEvent40Nop();
void vs_actors_animationEvent41Nop();
void vs_actors_setActorBonePoseLock(D_800F4538_t* arg0, int arg1, int arg2);
void vs_effects_makeSourceActorEffect(void);
short vs_event_eventPlaybackState(void);
extern u_char vs_actors_animationEventLengths[];
extern u_char vs_actors_drawnWeaponSoundIds[];
extern int vs_effects_effectBusyFlags;
extern u_short vs_actors_animationEventPoints[][4];

int vs_actors_runAnimationEvents(D_800F4538_t* actor, D_800F4538_unkC54* state, int mode);

void vs_actors_animationEvent40Nop(void);

void vs_actors_animationEvent41Nop(void);

void vs_actors_restartActorAnimationEvents(D_800F4538_t* arg0);

void vs_audio_playActorModelSound(vs_actors_ModelInstance* arg0, int arg1);

void vs_audio_playActorModelSoundVariant(int arg0, int arg1);

void vs_audio_playActorSoundPair(D_800F4538_t* arg0, int arg1, int arg2);

void vs_audio_playGimmickSoundPair(void* arg0, int arg1, int arg2);

void vs_audio_playActorSurfaceContactSound(int arg0, D_800F4538_t* arg1, int arg2);

void vs_actors_blendActorPoseHalfway(D_800F4538_unkC54* dst, D_800F4538_unkC54* src, int count);

typedef struct {
    char prefix[0x3A];
    u_short angleX, angleY;
    char padding[0x16];
    SVECTOR offset;
    char padding2[8];
    MATRIX matrix;
    SVECTOR rotation;
} actorTransformScratch;
extern struct {
    char prefix[0x1FD0];
    int scales[3];
    int pad1FDC; /* the 4th word of the last bone scale: 0x1FE0 bytes in all, up to vs_actors_roomActorScale */
} vs_actors_modelRenderContext;
void vs_actors_transformRootOffset(D_800F4538_t*);

void vs_actors_actorRootOffset(D_800F4538_t* actor);

extern MATRIX vs_render_cameraBasisMatrix;
extern MATRIX vs_render_actorCameraMatrix;
extern MATRIX vs_actors_boneMatrixScratch;

/* The block-scope static of the original function: the Zig reaches this storage through the views
 * (battle_statics.py, STATE.tsv). */
static MATRIX func_800AEF94__zero __attribute__((used));
static int func_800AEF94__reported __attribute__((used));
static int func_800AE47C__reported __attribute__((used));
void vs_core_mathMultiplyMatrixIntoRight(MATRIX*, MATRIX*);
typedef struct {
    char prefix[0x64];
    MATRIX matrix;
    char gap[8];
    VECTOR scale;
} cameraTransformScratch;

void vs_render_prepareActorCameraMatrices(MATRIX* source);

void vs_actors_stepSoundTransition(D_800F4538_t* arg0) __attribute__((unused));
void vs_actors_stepSoundTransition(D_800F4538_t* arg0);

void vs_actors_stepTextureAnimations(void*);
void vs_actors_stepTextureScrolling(void*);
void vs_actors_updatePalettePulse(void*, void*, int);
void vs_actors_updateActorAppearanceTransition(void*);
void vs_actors_updateActorRoute(int, D_800F4538_t*);
typedef struct objectAnimationState objectAnimationState;
void vs_field_updateGimmickMotion(objectAnimationState*, int);
void vs_actors_placeGimmick(D_800F45E0_t*, MATRIX*);
extern int vs_actors_renderPassCounter;
extern u_char vs_actors_isActorUpdateComplete, vs_actors_pushedGimmickIndex;

struct frameScratch {
    int unused;
    int depth;
};

void vs_actors_updateAndDrawRoomModels(MATRIX* camera);

void vs_actors_updateActorAnimationBlend(D_800F4538_t* arg0);

void vs_actors_alignPoseRotationBranches(SVECTOR* dst, SVECTOR* src, int count);

void vs_actors_advanceShadowBlend(D_800F45E0_t* arg0) __attribute__((unused));
void vs_actors_advanceShadowBlend(D_800F45E0_t* arg0);

/* The frame range and the data of the animation being decoded: vs_actors_advanceSkeletalAnimation's local, which it hands to each
 * vs_actors_decodeAnimationTrack (the PS1 kept it in the pad at 0x3EC). */
struct animationFrameScratch {
    char prefix[8];
    int first, last;
    int pad10; /* the guest pointer was here: a real pointer follows, at 0x14 .. 0x1C */
    u_char* data __attribute__((packed, aligned(4))); /* bytes of the animation data: any alignment */
};
PSX_ASSERT_SIZE(struct animationFrameScratch, 0x1c);
void vs_actors_decodeAnimationTrack(int, SVECTOR*, int, struct animationFrameScratch*);
void vs_actors_advanceSkeletalAnimation(D_800F4538_t* actor, D_800F4538_unkC54* state, int mode);

void vs_actors_decodeAnimationTrack(int offset, SVECTOR* value, int rotation, struct animationFrameScratch* frames);

int vs_field_gimmickSupportHeight(int x, int z);
int vs_gte_rsqrt(int);
short vs_event_eventPlaybackState(void);
extern u_char vs_actors_supportingGimmickIndex;

typedef struct {
    int unk0;
    int unk4;
} intPair;

void vs_actors_updateMotionAndLookAt(D_800F4538_t* actor, int arg1);

void vs_actors_transformRootOffset(D_800F4538_t* actor);

struct objectAnimationState {
    char prefix[8];
    int flags;
    char padC[3];
    u_char id, pad10;
    signed char delay;
    u_char parent, pad13;
    int pad14;
    short rotationTicks, mode;
    SVECTOR position;
    short rx, ry, rz, pad2A;
    short sx, sy, sz, pad32;
    short dx, dy, dz, orientation;
    short drx, dry, drz;
    char pad42[0x1A];
    u_char tileX, pad5D, tileZ, pad5F;
    char pad60[8];
    void* model; /* a pointer, so the object info below sits where D_800F45E0_t has it on a 64-bit build too */
    char modelData[8 * sizeof(D_800F4538_t2)];
    u_char material, durability, pad16E, parentObject, frame; /* the object info (D_800F45E0_t modelData.object.info) */
};
_Static_assert(__builtin_offsetof(struct objectAnimationState, model) == __builtin_offsetof(D_800F45E0_t, model)
        && __builtin_offsetof(struct objectAnimationState, material) == __builtin_offsetof(D_800F45E0_t, modelData.object.info)
        && __builtin_offsetof(struct objectAnimationState, frame) == __builtin_offsetof(D_800F45E0_t, modelData.object.info.motionFrame),
    "objectAnimationState views D_800F45E0_t");
int vs_field_canPlaceGimmickAtPoint(int, int, int);
int vs_field_sampleActorSupportHeight(SVECTOR*, int, int, int);
void vs_battle_aiAddAiTileOccupant(void*);
void vs_battle_aiReleaseAiDestinationTile(int, int);
void vs_field_updateGimmickMotion(objectAnimationState* object, int unused);

typedef struct {
    char prefix[8];
    u_int flags;
    char paddingC[3];
    u_char objectId;
    char padding10[0xA];
    short mode;
    short x, y, z, padding22;
    short rotationX, rotationY, rotationZ, padding2A;
    short scaleX, scaleY, scaleZ, padding32, padding34;
    short deltaY, padding38, orientation;
    char padding3C[0x2C];
    void* model; /* a pointer, so the palettes and the object info below sit where D_800F45E0_t has them on a 64-bit build too */
    char beforePalettes[6 * sizeof(D_800F4538_t2)];
    char savedState[32];
    char state[32];
    char padding16C[2]; /* the object info (D_800F45E0_t modelData.object.info) from here */
    u_char material, padding16F, frame;
} objectMotionContext;
_Static_assert(__builtin_offsetof(objectMotionContext, model) == __builtin_offsetof(D_800F45E0_t, model)
        && __builtin_offsetof(objectMotionContext, savedState) == __builtin_offsetof(D_800F45E0_t, modelData.palette.reference)
        && __builtin_offsetof(objectMotionContext, state) == __builtin_offsetof(D_800F45E0_t, modelData.palette.current)
        && __builtin_offsetof(objectMotionContext, material) == __builtin_offsetof(D_800F45E0_t, modelData.object.info.material)
        && __builtin_offsetof(objectMotionContext, frame) == __builtin_offsetof(D_800F45E0_t, modelData.object.info.motionFrame),
    "objectMotionContext views D_800F45E0_t");
extern u_char vs_field_gimmickSpinHeightSteps[], vs_field_gimmickSpinPitchSteps[], vs_field_gimmickSpinYawSteps[], vs_field_gimmickSpinRollSteps[];
extern u_char vs_field_gimmickBounceHeightSteps[], vs_field_gimmickTiltDepthSteps[], vs_field_gimmickTiltAngleSteps[], vs_field_gimmickRollHeightSteps[];
extern u_char vs_field_gimmickRollDisplacementSteps[], vs_field_gimmickRollAngleSteps[], vs_field_gimmickSquashHeightSteps[], vs_field_gimmickSquashScaleX[];
extern u_char vs_field_gimmickSquashScaleY[], vs_field_gimmickSquashScaleZ[];
int vs_field_setGimmickOrientation(int, int);

int vs_field_updateGimmickReactionAnimation(objectMotionContext* object);

int vs_field_gimmickSupportHeightBelow(int arg0, int arg1, int arg2);

/* Declared for the Zig's c module (the C bodies that declared them are gone). */
extern int sprintf(char*, const char*, ...);

/* Declared for the Zig's c module (the C bodies that declared them are gone). */
extern void pc_log(const char*);
extern void pc_actor_sfx_played(int slot, int id, int audible); /* pc/src/dev_rpc.c: RPC sfx's actor sounds */
