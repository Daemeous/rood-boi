#pragma once
#include "func_8006EBF8_t.h"
#include "pc/src/psx_types.h"

typedef struct {
    char tileX;
    char surface;
    char tileZ;
    u_int facing : 8;
} vs_field_ActorPlacement;

typedef struct {
    u_char actorId : 3;
    u_char unk0_3 : 1;
    u_char stackState : 2;
    u_char unk0_7 : 2;
    u_char subtype;
    u_char material;
    u_char carrier;
    u_char motionFrame; /* the frame of the object's fall, spin or reaction (44F14.c, vs_field_updateGimmickMotion) */
    u_char unk5;
    u_char unk6;
    u_char unk7;
    int unk8;
    int unkC;
    int unk10;
    int unk14;
    int unk18;
    int unk1C;
} D_800F4538_t2;

typedef struct {
    signed char x;
    signed char y;
    signed char z;
    u_char otDepth;
} D_800F4538_unk58;

typedef struct {
    u_char red;
    u_char green;
    u_char blue;
    u_char code;
} D_800F4538_unk58_2;

typedef struct {
    int color;
    u_char levelFrames;
    u_char radiusFrames;
    u_char reserved6;
    u_char reserved7;
    u_short level;
    short levelDelta;
    u_short radiusExpandRate;
    u_short radiusShrinkRate;
    short radiusExpandDelta;
    short radiusShrinkDelta;
} D_800F4538_unk1864;

typedef struct {
    SVECTOR turns[42]; /* each bone's turns as the animation decode leaves them (doubled: the chain halves them); [41] the root's offset */
    SVECTOR scaleKeys[42];
    SVECTOR rotationDeltas[42];
    SVECTOR scaleDeltas[42];
    u_short frame;
    u_short nextEventFrame;
    u_char* eventScript;
    int unk548_0 : 16;
    int holdingLastFrame : 1;
    int reachedEnd : 1;
    int unk548_18 : 14;
    int unk54C;
} D_800F4538_unkC54;

typedef struct {
    int length;
    u_char parentIndex;
    u_char unk5;
    u_char tag;
    u_char limbIds;
    u_char auxiliaryTag;
    u_char unk9;
    u_char jointInitValueLow;
    u_char jointInitValueHigh;
    u_char poseLockSlot;
    u_char unkD;
    u_char unkE;
    u_char unkF;
} _armature_t;

typedef struct {
    u_char unk0[48];
    /* Bytes from the header's own address, as the file stores them (never rewritten to addresses). */
    u_int akaoOffset;
    u_int groupOffset;
    u_int vertexOffset;
    u_int polyOffset;
    _armature_t armatures[0];
} vs_actors_ShpModel;
PSX_ASSERT_SIZE(vs_actors_ShpModel, 0x40);

typedef union {
    struct {
        u_char kind;
        u_char level;
        u_char flags;
        u_char parameter;
    } pulse;
    struct {
        u_char mode;
        u_char pan;
        u_char volume;
        u_char duration;
    } sfxOverride;
} D_800F4538_unk64;
PSX_ASSERT_SIZE(D_800F4538_unk64, 4);

typedef struct {
    u_char mode;
    u_char reserved1;
    u_char reserved2;
    u_char reserved3;
    u_short direction;
    short facing;
    u_int distance;
    int reserved0c;
    SVECTOR step;
} D_800F4538_unk1848;

typedef struct {
    u_char unk0[0x30];
    int texturesOffset;
    int vertexGroupsOffset;
    int verticesOffset;
    int polygonsOffset;
    u_char unk40[0x7C0];
} _wepModelOffsets;

typedef struct {
    u_char nBones;
    u_char nVertexGroups;
    u_short nTriangles;
    u_short nQuads;
    u_short nOther;
    char skip : 1;
    char visible : 1;
    char freeze : 1;
    char uvLayout : 1;
    char textureSlotCountMinusOne : 3;
    char isParsed : 1;
    u_char actionAnimationState : 4;
    u_char isCulled : 1;
    u_char isAttached : 1;
    u_char movementPending : 1;
    u_char soundEnabled : 1;
    u_char movementMode : 3;
    u_char locomotionState : 2;
    u_char motionLocked : 1;
    u_char isJumping : 1;
    u_char weaponDrawn : 1;
    u_char reactionState : 4;
    u_char poseState : 3;
    u_char unkB_7 : 1;
    u_char supportLayer : 4;
    u_char placementLayer : 4;
    u_char unkD;
    u_char copiedWordCount;
    u_char slot;
    u_char variant;
    u_char jumpCountdown;
    u_char attachParent;
    union {
        u_char attachBone;
        u_char interactingGimmickId;
        u_char companionMarker;
    } attachment;
    u_short lookYaw;
    u_short lookPitch;
    u_short turnFrames;
    u_short translationFrames;
    SVECTOR position;
    short rotationX;
    short facing;
    short rotationZ;
    short reserved2a;
    short scaleX;
    short scaleY;
    short scaleZ;
    short unk32;
    SVECTOR rootMotion;
    short rotationStepX;
    short facingDelta;
    short rotationStepZ;
    u_short unk42;
    SVECTOR scaleDelta;
    int groundedXy;
    short groundedZ;
    short previousFacing;
    int baseColor;
    D_800F4538_unk58_2 tint;
    u_char currentTileX;
    u_char currentTileLayer;
    u_char currentTileZ;
    u_char currentTileSpare;
    u_char lastTouchedTileX;
    u_char previousTileLayer;
    u_char lastTouchedTileZ;
    u_char previousTileSpare;
    D_800F4538_unk64 palettePulse;
    vs_actors_ShpModel* model;
} vs_actors_ModelInstance;

typedef struct {
    u_char timeline : 4;
    u_char mode : 4;
    u_char currentFrame;
    u_char keyIndex;
    u_char ticks;
} vs_actors_TextureAnimationSlot;

typedef struct {
    u_char x;
    u_char y;
    u_char w;
    u_char h;
} texMapOverlay_t;

typedef union {
    struct {
        u_short armatureValue;
        u_short initialAngle;
    } initialization;
    struct {
        u_short step;
        u_short angle;
    } spin;
} vs_actors_JointSlot;
PSX_ASSERT_SIZE(vs_actors_JointSlot, 4);

typedef struct {
    vs_actors_ModelInstance instance;
    MATRIX bones[42];
    u_char routePhase : 2;
    u_char routeUsesDuration : 1;
    u_char isCarrying : 1;
    u_char attachedChildCount : 2;
    u_char unk5AC_6 : 1;
    u_char momentumStop : 1;
    u_int customTint : 1;
    u_int bypassActorCollision : 1;
    u_int bypassTerrainCollision : 1;
    u_int ignoredByCollision : 1;
    u_int wallContact : 1;
    u_int onLedge : 1;
    u_int wasOnLedge : 1;
    u_int isRunning : 1;
    u_int animationEventFlag : 1;
    u_int unk5AC_17 : 1;
    u_int advanceRequested : 1;
    u_int unk5AC_19 : 1;
    u_int actionLocked : 1;
    u_int isSwaying : 1;
    u_int swayReturning : 1;
    u_int verticesDisplaced : 1;
    u_int inactive : 1;
    u_int unk5AC_25 : 2;
    u_int is8bitTexture : 1;
    u_int supportGimmick : 4;
    u_char jumpProfileAndStarted : 3;
    u_char fastAnimation : 1;
    u_char rootKeyPinned : 1;
    u_char holdsTextureSlots : 1;
    u_char unk5B0_6 : 2;
    u_char sequenceModelId;
    u_char framesPerStep;
    u_char idleTicks;
    u_char commonEntryCount;
    u_char commonAnimationCount;
    u_char battleAnimationCount;
    u_char tickRemainder;
    u_char animationId;
    u_char runSpeed;
    u_char walkSpeed;
    u_char textureSlot;
    short animationLength;
    short speedQuarters;
    u_short turnRate;
    u_short moveRate;
    u_short routeMoveRate;
    u_short routeTurnRate;
    u_short scaleFrames;
    u_short transitionFrames;
    char blendFrame;
    char blendFrames;
    short unk5CE;
    void* ownedSequence;
    void* commonSequence;
    void* battleSequence;
    void* sharedSequences[4];
    SVECTOR routeTarget;
    texMapOverlay_t texMapOverlays[8];
    u_char textureCellOrigins[0x24];
    int unk638;
    u_short collisionRadius; /* the actor's collision radius (set from its stats): 0x80 and over is a large actor, whose animation blends take twice the frames */
    u_short menuCameraHeightOffset;
    u_char collisionFootprint[6];
    u_short targetPointHeight;
    u_int unk648_0 : 16;
    u_int floorLit : 1;
    u_int unk648_17 : 15;
    u_short shadowRadius;
    u_short shadowRadiusExpandRate;
    u_short shadowRadiusShrinkRate;
    u_short unk652;
    u_short unk654;
    u_short menuCameraDistance;
    u_short unk658;
    short anchorHeight;
    int unk65C;
    int unk660;
    u_int btSeqLbas[12];
    u_short chainAttackAnimationIds[12];
    u_int spSeqLbas[4];
    struct {
        int reserved6bc[4];
        union {
            struct {
                u_short spSeqSizes[4];
                int reserved6d4[2];
            } layout;
            u_short loadLengths[8];
        } lengths;
    } specialSequenceData;
    int opaque6dc;
    u_char queuedAnimation;
    u_char queuedBlendFrames;
    u_char queuedStartFrame;
    u_char animationSet;
    u_char contactKind;
    u_char travelAnimation;
    u_short modelId;
    short clutA;
    short clutB;
    short ledgeHeight;
    u_char platformOffsetX;
    u_char platformOffsetZ;
    u_char fadeBlue;
    u_char fadeGreen;
    u_char fadeRed;
    u_char unk6F3;
    D_800F4538_unk58 companionState;
    D_800F4538_unk58_2 companionColor;
    SVECTOR soundPosition;
    D_800F4538_unkC54 blendPose;
    D_800F4538_unkC54 pose;
    u_char palettes[0x280];
    u_char basePalette[0x3C0];
    D_800F4538_unk64 actorSoundOverride;
    D_800F4538_unk64 actorSoundOverrideTarget;
    u_char platformAnchor[8];
    SVECTOR headTracking;
    signed char headTrackTarget;
    u_char companionSlot;
    u_char terrainFacing;
    u_char ledgeAttempts;
    short moveFacing;
    u_char textureAnimationFrames[0xA];
    vs_actors_TextureAnimationSlot textureAnimationSlots[2];
    short destinationX;
    short jumpFrames;
    short destinationZ;
    short destinationMode;
    u_char textureScroll[0x20];
    short scale;
    u_char textureRowOffsets[2];
    short momentumDistance;
    short momentumDirection;
    short unk1844;
    u_char runFrames;
    u_char slowTicks;
    D_800F4538_unk1848 turnState;
    u_char opaque1860;
    u_char unk1861;
    u_char unk1862;
    u_char unk1863;
    D_800F4538_unk1864 shadowBlend;
    int savedPlacement;
    int animationTableToken;
    vs_actors_JointSlot jointSlots[4];
    u_char lockedBoneMatrices[2][0x20];
    u_char lockedBones[2];
    short pendingTargetX;
    short pendingTargetZ;
    short previousTargetX;
    short previousTargetZ;
} D_800F4538_t;

/* The room an actor's object takes in its heap block: the object, rounded up to 0x100 bytes. */
#define VS_OBJECT_REGION (((unsigned long)sizeof(D_800F4538_t) + 0xFF) & ~0xFFUL)

/* The C view of actor appearance fields. Keep the shared record above for
 * the Zig views generated from its layout. */
#define VS_ACTOR_OFFSET(field) __builtin_offsetof(D_800F4538_t, field)
#define VS_ACTOR_FIELD_END(field) (VS_ACTOR_OFFSET(field) + sizeof(((D_800F4538_t*)0)->field))
#define VS_ACTOR_GAP(first, last) (VS_ACTOR_OFFSET(last) - VS_ACTOR_FIELD_END(first))
typedef struct __attribute__((may_alias)) {
    vs_actors_ModelInstance instance;
    MATRIX bones[42];
    u_int poseFlags;
    u_char beforeSpeeds[VS_ACTOR_OFFSET(runSpeed) - VS_ACTOR_FIELD_END(bones) - sizeof(u_int)];
    u_char runSpeed;
    u_char walkSpeed;
    u_char textureSlot;
    short animationFrameCount;
    u_char beforeBlend[VS_ACTOR_GAP(animationLength, blendFrame)];
    char blendFrame;
    char blendFrameCount;
    u_char beforeAnimationRecord[VS_ACTOR_GAP(blendFrames, animationSet)];
    u_char animationRecord;
    u_char beforeCluts[VS_ACTOR_GAP(animationSet, clutA)];
    short clutA;
    short clutB;
    short ledgeHeight;
    u_char platformOffsetX;
    u_char platformOffsetZ;
    u_char fadeBlue;
    u_char fadeGreen;
    u_char fadeRed;
    u_char beforeCompanionOffset[VS_ACTOR_GAP(fadeRed, companionState)];
    struct {
        signed char offsetX;
        signed char offsetY;
        signed char offsetZ;
        u_char depthBias;
    } companionOffset;
    D_800F4538_unk58_2 companionColor;
    u_char beforePaletteFade[VS_ACTOR_GAP(companionColor, textureAnimationFrames)];
    u_char paletteFadeState[2];
    u_char beforeScale[VS_ACTOR_OFFSET(scale) - VS_ACTOR_OFFSET(textureAnimationFrames) - 2];
    short scale;
    u_char beforeShadow[VS_ACTOR_GAP(scale, shadowBlend)];
    D_800F4538_unk1864 shadowBlend;
    u_char beforeAnimationTable[VS_ACTOR_GAP(shadowBlend, animationTableToken)];
    int animationTableToken;
    u_char beforeLockedBones[VS_ACTOR_GAP(animationTableToken, lockedBoneMatrices)];
    MATRIX lockedBoneMatrices[2];
    u_char lockedBones[2];
    short pendingTargetX;
    short pendingTargetZ;
} vs_actors_RecordAppearance;

#define VS_ACTOR_CHECK(name, field) \
    _Static_assert(__builtin_offsetof(vs_actors_RecordAppearance, name) == VS_ACTOR_OFFSET(field), \
        "actor appearance layout: " #name)
_Static_assert(__builtin_offsetof(vs_actors_RecordAppearance, poseFlags) == VS_ACTOR_FIELD_END(bones),
    "actor pose flags follow the bone matrices");
VS_ACTOR_CHECK(instance, instance);
VS_ACTOR_CHECK(bones, bones);
VS_ACTOR_CHECK(runSpeed, runSpeed);
VS_ACTOR_CHECK(walkSpeed, walkSpeed);
VS_ACTOR_CHECK(textureSlot, textureSlot);
VS_ACTOR_CHECK(animationFrameCount, animationLength);
VS_ACTOR_CHECK(blendFrame, blendFrame);
VS_ACTOR_CHECK(blendFrameCount, blendFrames);
VS_ACTOR_CHECK(animationRecord, animationSet);
VS_ACTOR_CHECK(clutA, clutA);
VS_ACTOR_CHECK(clutB, clutB);
VS_ACTOR_CHECK(ledgeHeight, ledgeHeight);
VS_ACTOR_CHECK(platformOffsetX, platformOffsetX);
VS_ACTOR_CHECK(platformOffsetZ, platformOffsetZ);
VS_ACTOR_CHECK(fadeBlue, fadeBlue);
VS_ACTOR_CHECK(fadeGreen, fadeGreen);
VS_ACTOR_CHECK(fadeRed, fadeRed);
VS_ACTOR_CHECK(companionOffset, companionState);
VS_ACTOR_CHECK(companionColor, companionColor);
VS_ACTOR_CHECK(paletteFadeState, textureAnimationFrames);
VS_ACTOR_CHECK(scale, scale);
VS_ACTOR_CHECK(shadowBlend, shadowBlend);
VS_ACTOR_CHECK(animationTableToken, animationTableToken);
VS_ACTOR_CHECK(lockedBoneMatrices, lockedBoneMatrices);
VS_ACTOR_CHECK(lockedBones, lockedBones);
VS_ACTOR_CHECK(pendingTargetX, pendingTargetX);
VS_ACTOR_CHECK(pendingTargetZ, pendingTargetZ);
#undef VS_ACTOR_CHECK
#undef VS_ACTOR_GAP
#undef VS_ACTOR_FIELD_END
#undef VS_ACTOR_OFFSET

static inline vs_actors_RecordAppearance* vs_actors_recordAppearance(void* actor)
{
    return actor;
}

typedef struct {
    u_char nBones;
    u_char nVertexGroups;
    u_short nTriangles;
    u_short nQuads;
    u_short nOther;
    u_char actorId : 4;
    u_char shown : 1;
    u_char isWideTexture : 1;
    u_char brightnessOverride : 1;
    u_char isDoubleClut : 1;
    u_char ownerMotionState : 4;
    u_char material : 4;
    u_char unkA_0 : 7;
    u_char unkA_7 : 1;
    u_char nClutColors;
    u_char attachmentSlot;
    u_char attachmentBone;
    u_char modelId;
    u_char texSlot;
    u_char clutSlotOffset;
    u_char scale; /* the weapon's scale in 64ths (64 = 1: 0 hides it) */
    u_char scaleTarget; /* where a scale change is going */
    u_char scaleSteps; /* the frames of it that are left */
    int unk14;
    short unk18;
    short unk1A;
    int unk1C; /* the PS1's offsets pointer; offsets is at the end, so the matrices at +0x20 keep their place */
    short unk20;
    short unk22;
    short unk24;
    short unk26;
    int unk28[12];
    D_800F4538_unk58_2 unk58;
    char unk5C;
    char unk5D;
    char unk5E;
    char unk5F;
    int unk60;
    u_char unk64;
    u_char unk65;
    u_char unk66;
    u_char unk67;
    int unk68;
    u_char unk6C[0x34];
    u_char unkBoneInfo[4][8];
    u_short palettes[7][64];
    u_short workingPalette[96];
    u_short uploadPalette[96];
    u_char brightness;
    u_char unk5C1;
    u_short unk5C2;
    int unk5C4;
    int unk5C8;
    char unk5CC;
    char unk5CD;
    short unk5CE;
    int unk5D0;
    int unk5D4;
    int unk5D8;
    int unk5DC;
    int unk5E0;
    int unk5E4;
    _wepModelOffsets* offsets;
    void* seq; /* the PS1's unk5D8 */
} vs_battle_wepModels_t;

typedef struct {
    u_char unk0[0x3C];
    u_int unk3C; /* polyOffset */
} D_800F45E0_unk68;
PSX_ASSERT_SIZE(D_800F45E0_unk68, 0x40);

typedef struct {
    char boneCount;
    char unk1;
    char unk2;
    char unk3;
    int reserved4;
    char unk8_0 : 1;
    char unk8_1 : 1;
    char unk8_2 : 1;
    char unk8_3 : 1;
    char unk8_4 : 1;
    char unk8_5 : 1;
    char unk8_6 : 1;
    char unk8_7 : 1;
    u_char unk9_0 : 4;
    u_char unk9_4 : 4;
    u_char unkA_0 : 3;
    u_char unkA_3 : 2;
    u_char unkA_5 : 2;
    u_char unkA_7 : 1;
    u_char unkB_0 : 4;
    u_char unkB_4 : 3;
    u_char unkB_7 : 1;
    u_char unkC_0 : 4;
    u_char unkC_4 : 4;
    u_char unkD;
    u_char unkE;
    u_char slot;
    u_char unk10;
    u_char unk11;
    u_char parent;
    u_char linkedGimmick;
    int unk14;
    short rotationTicks;
    short mode;
    short positionX;
    short positionY;
    short positionZ;
    short unk22;
    short rotationX;
    short rotationY;
    int rotationZWord;
    short scaleX;
    short scaleY;
    short scaleZ;
    short unk32;
    short slideX;
    short velocityY;
    short slideZ;
    short orientation;
    int unk3C;
    int unk40;
    int unk44;
    int unk48;
    int lastPositionXY;
    short lastPositionZ;
    short savedRotationY;
    int baseColor;
    D_800F4538_unk58_2 tint;
    char tileX;
    volatile char tileLayer; // dear god why
    char tileZ;
    char tileExtra;
    int savedTile;
    D_800F4538_unk64 palettePulse;
    D_800F45E0_unk68* model;
    union {
        struct {
            MATRIX bones[5];
            SVECTOR localRotation;
        } transform;
        struct {
            u_char beforePalettes[6 * sizeof(D_800F4538_t2)];
            u_short reference[16];
            u_short current[16];
        } palette;
        struct {
            u_char beforeInfo[8 * sizeof(D_800F4538_t2)];
            D_800F4538_t2 info;
        } object;
        D_800F4538_t2 storage[42];
    } modelData;
    u_int unk5AC_0 : 4;
    u_int unk5AC_4 : 2;
    u_int unk5AC_6 : 2;
    u_int unk5AC_8 : 1;
    u_int unk5AC_9 : 2;
    u_int unk5AC_11 : 1;
    u_int unk5AC_12 : 1;
    u_int unk5AC_13 : 1;
    u_int unk5AC_14 : 1;
    u_int unk5AC_15 : 1;
    u_int unk5AC_16 : 2;
    u_int unk5AC_18 : 1;
    u_int unk5AC_19 : 1;
    u_int unk5AC_20 : 1;
    u_int unk5AC_21 : 1;
    u_int unk5AC_22 : 1;
    u_int unk5AC_23 : 1;
    u_int unk5AC_24 : 1;
    u_int unk5AC_25 : 7;
    u_char unk5B0;
    u_char unk5B1;
    u_char framesPerStep;
    u_char unk5B3;
    u_char unk5B4;
    u_char unk5B5;
    u_char unk5B6;
    u_char unk5B7;
    u_char unk5B8;
    u_char unk5B9;
    u_char unk5BA;
    u_char unk5BB;
    short unk5BC;
    short unk5BE;
    u_char unk5C0;
    u_char unk5C1;
    u_short unk5C2;
    int unk5C4;
    int scaleFrames;
    char unk5CC;
    char unk5CD;
    short unk5CE;
    void* unk5D0;
    void* unk5D4;
    void* unk5D8;
    void* unk5DC[4];
    union {
        u_char bytes[0x52];
        struct {
            u_char beforeRadius[0x50];
            u_short slideRadius;
        } slide;
    } movementData;
    u_short unk63E;
    u_char unk640[8];
    int unk648;
    u_char unk64C;
    u_char unk64D;
    u_short unk64E;
    u_short unk650;
    u_short unk652;
    u_short unk654;
    u_short unk656;
    u_char unk658[0x88];
    u_char queuedAnimation;
    u_char unk6E1;
    u_char unk6E2;
    u_char unk6E3;
    u_char unk6E4;
    u_char unk6E5;
    u_short unk6E6;
    short unk6E8;
    short unk6EA;
    int unk6EC;
    u_char unk6F0;
    u_char fadeGreen;
    u_char fadeRed;
    u_char unk6F3;
    D_800F4538_unk58 unk6F4;
    D_800F4538_unk58_2 unk6F8;
    int unk6FC;
    int unk700;
    D_800F4538_unkC54 blendPose;
    D_800F4538_unkC54 pose;
    union {
        u_char bytes[0x658];
        struct {
            u_char beforePalettes[0x280];
            u_short reference[0xA0];
            u_short current[0xA0];
        } clut;
    } appearanceData;
    u_char unk17FC;
    u_char companionSlot;
    u_char unk17FE;
    u_char unk17FF;
    u_char unk1800[0x3C];
    short unk183C;
    short unk183E;
    short unk1840;
    short unk1842;
    short unk1844;
    u_char unk1846;
    u_char unk1847;
    u_char unk1848;
    u_char unk1849;
    u_char unk184A;
    u_char unk184B;
    u_short unk184C;
    u_short unk184E;
    u_int unk1850;
    u_char unk1854[0x10];
    D_800F4538_unk1864 shadowBlend;
    int savedPlacement;
    int unk187C;
} D_800F45E0_t;

int vs_actors_actorPlacement(int, void*);
void vs_actors_actorSavedPlacement(int, int, func_8006EBF8_t*);
void vs_actors_beginActorJumpMovement(int, int, int);
void vs_actors_updateRoomActorMovement(void);
void vs_actors_placeActorInRoom(int, vs_field_ActorPlacement*, int, int);
void vs_field_snapRoomActorsToSupport(void);
D_800F4538_t* vs_field_findActorAboveGimmick(D_800F45E0_t* arg0, u_int arg1);
void vs_actors_drawActorModelWhileHidden(int, MATRIX*);
void vs_actors_translateActorByAtRate(int, SVECTOR*, int);
int vs_actors_findNearestActorAhead(int, int, int);
int vs_field_findInteractableGimmickAhead(int);
int vs_field_beginGimmickInteraction(int);
int vs_field_areGimmicksMoving(void);
void vs_actors_updateActorMovement(int);

extern D_800F4538_t* vs_actors_actorRecords[17];
extern vs_battle_wepModels_t* vs_battle_wepModels[20];
extern D_800F45E0_t* vs_field_gimmickInstances[16];
