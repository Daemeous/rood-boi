#include "common.h"
#include "146C.h"
#include "pc/src/game/SLUS_010.40/main.h"
#include <abs.h>
#include <memory.h>
#include <rand.h>
#include <stdio.h>
#include <string.h>
#include "pc/src/psx_types.h"
#ifdef ROOD_PC
#include "pc/src/widescreen.h"
#include "pc/src/hud/hud_hook.h"
#endif

/* One entry of a script block's table (vs_field_createRoomEffectObjects builds them on the heap): the effect file's record and
 * the script's cursor. vs_field_executeRoomEffectCommands steps the cursor; the handlers read and write the rest. */
typedef struct {
    int* sceneEntry;
    void* scriptCursor;
    short objectId;
    short unkA;
    int positionX;
    int positionY;
    int positionZ;
    int motionFrame;
    SVECTOR rotation;
    short velocityX;
    short velocityY;
    short velocityZ;
    short linearDamping;
    short angularVelocityX;
    short angularVelocityY;
    short angularVelocityZ;
    short angularDamping;
} func_80092F74_t;

/* A script command (file data): its length and opcode, then its parameters. */
typedef struct {
    int unk0;
    union {
        u_short u16[2];
        short s16[2];
        int s32;
    } operands[4];
    int extraOperandOne;
    int extraOperandTwo;
} vs_field_RoomEffectCommand;

typedef struct {
    int geometryOffset;
    char needsReset;
    char startsInactive;
    char kind;
    char axis;
    int angularVelocity;
    int acceleration;
    int dampingShift;
    int angle;
    int restAngle;
    int startAngle;
    int initialVelocity;
} vs_field_SwingEffectRecord;

typedef struct {
    char isActive;
    u_char kindOrObjectCount;
    char isUpdateEnabled;
    char reserved03;
    vs_field_SwingEffectRecord* currentData;
    vs_field_SwingEffectRecord* originalData;
} vs_field_RoomEffectInstance;

typedef struct {
    short size;
    short opcode;
} vs_field_RoomEffectCommandHeader;

typedef struct {
    u_short positionX;
    u_short positionY;
    u_short positionZ;
    u_short unk6;
    char kind;
    char unk9;
    char unkA;
    char frame;
    short unkC;
    char unkE;
    char unkF;
} func_800962E4_t;

typedef struct {
    u_char unk0[0xC];
    u_char red1;
    u_char green1;
    u_char unkE;
    u_char unkF;
    u_char red2;
    u_char green2;
    u_char unk12;
    u_char unk13;
    u_char red3;
    u_char green3;
    u_char unk16[0xA];
} vs_field_MpdTriangleColorView;

typedef struct {
    u_char unk0[0xC];
    u_char red1;
    u_char green1;
    u_char unkE;
    u_char unkF;
    u_char red2;
    u_char green2;
    u_char unk12;
    u_char unk13;
    u_char red3;
    u_char green3;
    u_char unk16[0xE];
    u_char red4;
    u_char green4;
    u_char unk26;
    u_char unk27;
} vs_field_MpdQuadColorView;

/* The two effects that move a polygon's texture (kinds 0 and 2) hold its offset here; the room's renderer draws the polygon's base UVs
 * plus that offset (pc/src/room_effects.c), and nothing writes the polygon. `unstepped` is the record's first byte after the polygon's
 * offset, which vs_field_initializeRoomEffects sets for every kind (vs_field_SwingEffectRecord.needsReset): until the effect's first
 * step the polygon is drawn with its own UVs, as the disc has them. */
typedef struct {
    int geometryOffset;
    u_char unstepped;
    char startsInactive;
    char kind;
    u_char delay;
    u_char baseU;
    u_char baseV;
    u_char frameCount;
    u_char columns;
    u_char frameWidth;
    u_char frameHeight;
    u_char tick;
    u_char frame;
    u_char u[4];
    u_char v[4];
} vs_field_TextureFrameEffect;

typedef struct {
    int geometryOffset;
    u_char unstepped;
    char startsInactive;
    char kind;
    u_char delay;
    u_char baseU;
    u_char baseV;
    u_char width;
    u_char height;
    u_char currentU;
    u_char currentV;
    u_char windowWidth;
    u_char windowHeight;
    signed char stepU;
    signed char stepV;
    u_char tick;
    char unk13;
    u_char u[4];
    u_char v[4];
} vs_field_TextureScrollEffect;

typedef struct {
    u_char tick;
    u_char frame;
    u_char frameCount;
    u_char columns;
    char unk4[3];
    u_char delay;
    int scrollStep;
    RECT rect;
} func_80091FE8_t;

typedef struct {
    u_char count;
    u_char unk1;
    u_char active;
    u_char unk3;
} func_80092548_t;

short vs_field_floorHeightAt(int, int);
void vs_effects_initializeFallingWeatherParticles(int, int);
void vs_effects_initializeScreenWeatherParticles(int, int);
void vs_effects_drawRainParticles(void);
void vs_effects_initializeRisingEmberParticles(int, int);
void vs_effects_drawRisingEmberParticles(void);
void vs_effects_drawSnowParticles(void);
void vs_effects_drawScreenWeatherParticles(void);
void vs_effects_updateWeatherWindVector(void);
int vs_battle_clamp(short, int, int);
void vs_field_applyWeatherIntensity(void);
void vs_field_createRoomEffectObjects(vs_field_RoomEffectInstance*);
int vs_field_executeRoomEffectCommands(func_80092F74_t*, int, vs_field_RoomEffectInstance*);
int vs_field_startRoomEffect(int);
void vs_field_writeRoomEffectTransform(func_80092F74_t* arg0);
int vs_field_stepRoomEffectGravity(func_80092F74_t* arg0);
int vs_field_stepRoomEffectDampedMotion(func_80092F74_t* arg0);
int vs_battle_queueActorStatusLabel(int, int, int, int);
int vs_battle_drawValueLabelCaption(int, int, D_800F1BAC_t*);
void vs_battle_drawActorMarker(int, int);
int vs_actors_targetPoint(int, int, SVECTOR*, int);
int vs_actors_findBoneIndex(int, int, int);
int vs_actors_anchorPoint(int, int, SVECTOR*, int);
int vs_actors_getBoneEndpointByIndex(int, int, u_short*, int);
void* vs_battle_reserveFloatingLabel();
void vs_battle_removeFloatingLabel(int);

extern int (*const vs_field_textureEffectHandlers[])(vs_field_SwingEffectRecord*);
extern int (*const vs_field_roomEffectOpcodeHandlers[])(func_80092F74_t*, vs_field_RoomEffectCommandHeader*);
extern char vs_field_weatherVolumeByIntensity[];
extern int vs_battle_markerFrameScreenCorners[6][4];
extern u_short vs_battle_markerFrameTexCoords[6][4];
extern int vs_battle_markerIconOffsets[6];
extern int vs_battle_actorMarkerSides;
int vs_core_mathAddPackedScreenCoordinates(int, int);
int vs_field_gimmickSubtype(int);
void vs_battle_drawDirectionalGroundMarker(SVECTOR*, int);
extern RECT vs_battle_labelCaptionRects[];
typedef struct {
    u_char count;
    u_char labels[2];
    u_char color;
} CombatLabel;
extern CombatLabel vs_battle_statusLabelLayouts[];
extern const CVECTOR vs_battle_statusLabelColors[];
extern const RECT vs_battle_statChangeFirstWordRects[7];
extern const RECT vs_battle_statChangeSecondWordRects[13];
extern int vs_battle_valueCaptionRectIndices[];
extern short vs_battle_lockedLabelHalfHeights[];
extern RECT vs_battle_lockedLabelPieces[];
extern u_short vs_field_roomAnimationTicks;
extern short vs_field_isRoomEffectSoundRestored;
extern short vs_field_weatherParameters[];
extern short vs_field_weatherIntensityScale;
extern short vs_field_weatherIntensityStep;
extern short vs_field_backgroundOffsetX;
extern short vs_field_backgroundOffsetY;
extern short vs_field_weatherAmbientSoundId;
extern short vs_field_weatherParticleCount;
extern short vs_field_weatherParticleCapacity;
extern short vs_field_weatherIntensity;
extern char vs_field_roomWeatherKind;
extern char vs_field_isWeatherVariationEnabled;
extern void* vs_field_weatherParticles;
vs_field_RoomEffectInstance vs_field_roomEffectInstances[96]; /* 0x480 bytes of 12-byte entries on the PS1 */

/* room_effects.c: whether slot is running and its record (the PS1 reads were by byte offset). */
int pc_effect_slot(int slot, const unsigned char** record)
{
    const vs_field_RoomEffectInstance* e = &vs_field_roomEffectInstances[slot];
    *record = (const unsigned char*)e->currentData;
    return e->isActive && e->isUpdateEnabled;
}
extern short vs_field_roomEffectSoundId;
extern char vs_field_textureEffectCount;
extern char vs_field_roomEffectScriptCount;
extern char vs_battle_actorMarkers[];
extern short vs_battle_actorMarkersHidden;
extern short vs_battle_abilityTimingCueFrames;
extern short vs_battle_statusLabelStepTimer;
extern short vs_battle_ashleyStatusLabelsSuppressed;
extern short vs_battle_placedLabelCount;
extern short vs_battle_floatingLabelCount;
void vs_battle_drawAbilityTimingCue(void);
void vs_battle_placeActorValueLabel(short*, D_800F1BAC_t*);
void vs_battle_advanceFloatingLabelQueue(D_800F1BAC_t*);
void vs_battle_drawActorValueLabel(int, int, D_800F1BAC_t*);
void vs_battle_drawLockedFloatingLabel(int, int, D_800F1BAC_t*);
void vs_battle_drawActorStatusLabel(int, int, D_800F1BAC_t*);
void vs_battle_drawAbilityTimingResult(int, int, D_800F1BAC_t*);
void vs_battle_drawChainCount(int, int, D_800F1BAC_t*);
void vs_battle_drawEquipmentStatChange(int, int, D_800F1BAC_t*);
void vs_battle_compactFloatingLabels(int);
extern SVECTOR vs_battle_abilityTimingCuePosition;

INCLUDE_RODATA("build/src/BATTLE/BATTLE.PRG/nonmatchings/2842C", vs_field_weatherVolumeByIntensity);

void vs_field_setRoomWeather(int arg0);

#ifdef ROOD_PC
/* The game's room weather, including event-script overrides. A room's
 * generated moon must not shine through the overcast during rain. Keep
 * this a render-only query: the original weather update remains unchanged. */
int pc_weather_raining(void)
{
    return vs_battle_roomData.sectionB != NULL && vs_field_roomWeatherKind == 1;
}
#endif

void vs_field_updateRoomWeather(void);

int vs_battle_clamp(short arg0, int arg1, int arg2);

void vs_field_applyWeatherIntensity(void);

void vs_field_setWeatherVariationEnabled(int arg0);

void vs_field_setWeatherIntensity(int arg0);

void vs_field_setWeatherWindAngles(int arg0, int arg1);

void vs_field_releaseWeatherParticles(void);

int vs_field_setWeatherAmbientSound(int arg0);

void vs_field_setRoomBackgroundOffset(int arg0, int arg1);

void vs_field_duckWeatherAmbientSound(int arg0);

void* vs_field_findRoomGeometryGroup(int arg0);

int vs_field_showRoomGeometryGroup(int arg0);

int vs_field_hideRoomGeometryGroup(int arg0);

int vs_field_swapRoomGeometryGroupFlags(int arg0, int arg1);

int vs_field_addRoomGeometryDepthBias(int arg0, int arg1);

int vs_field_disableRoomGeometryGroup(int arg0);

void vs_field_updateRoomEffects(void);

int vs_field_advanceRoomTextureFrames(vs_field_TextureFrameEffect* arg0);

int vs_field_scrollRoomTextureCoordinates(vs_field_TextureScrollEffect* arg0);

int vs_field_animateRoomTextureImages(func_80091FE8_t* arg0);

int vs_field_updateRoomRotationEffect(vs_field_SwingEffectRecord* arg0);

int vs_field_skipRoomEffectCommand(void);

void vs_field_initializeRoomEffects(void);

void vs_field_createRoomEffectObjects(vs_field_RoomEffectInstance* arg0);

int vs_field_startRoomEffect(int arg0);

int vs_field_releaseRoomEffects(void);

int vs_field_executeRoomEffectCommands(func_80092F74_t* arg0, int arg1, vs_field_RoomEffectInstance* arg2);

int vs_field_setRoomEffectBoxVelocity(func_80092F74_t* arg0, vs_field_RoomEffectCommand* arg1);

int vs_field_setRoomEffectVelocity(func_80092F74_t* arg0, vs_field_RoomEffectCommand* arg1);

int vs_field_setRoomEffectTransform(func_80092F74_t* arg0, vs_field_RoomEffectCommand* arg1);

void vs_field_writeRoomEffectTransform(func_80092F74_t* arg0);

int vs_field_roomEffectSkip2(func_80092F74_t* arg0 __attribute__((unused)), vs_field_RoomEffectCommand* arg1 __attribute__((unused)));

int vs_field_hideRoomEffectObject(func_80092F74_t* arg0, vs_field_RoomEffectCommand* arg1 __attribute__((unused)));

int vs_field_executeRoomEffectShowGroup(func_80092F74_t* arg0, vs_field_RoomEffectCommand* arg1);

int vs_field_advanceRoomEffectMotion(func_80092F74_t* arg0, vs_field_RoomEffectCommand* arg1);

int vs_field_stepRoomEffectGravity(func_80092F74_t* arg0);

int vs_field_stepRoomEffectDampedMotion(func_80092F74_t* arg0);

int vs_field_executeRoomEffectPlaySound(func_80092F74_t* arg0, vs_field_RoomEffectCommand* arg1);

int vs_field_executeRoomEffectStopSound(func_80092F74_t* arg0, vs_field_RoomEffectCommand* arg1);

int vs_field_executeRoomEffectStartEffect(func_80092F74_t* arg0 __attribute__((unused)), vs_field_RoomEffectCommand* arg1);

int vs_field_executeRoomEffectHideGroup(func_80092F74_t* unk0 __attribute__((unused)), vs_field_RoomEffectCommand* arg1);

int vs_field_executeRoomEffectStopScript(func_80092F74_t* arg0, vs_field_RoomEffectCommand* arg1);

int vs_field_roomEffectSkip11(func_80092F74_t* arg0 __attribute__((unused)), vs_field_RoomEffectCommand* arg1 __attribute__((unused)));

int vs_field_toggleRoomEffectUpdates(int arg0);

int vs_field_isRoomEffectActive(int arg0);

void vs_field_finishRoomDoorRotation(int arg0);

void vs_field_finishRoomTiltRotation(int arg0);

void vs_field_duckRoomEffectSound(int arg0);

void vs_field_swapRoomGeometryRedGreen(int arg0);

void vs_field_restoreRoomEffectSoundVolume(void);

void vs_field_restartRoomEffectSound(void);

void vs_battle_resetFloatingLabels(void);

int vs_battle_queueWorldLockedLabel(u_short* arg0);

int vs_battle_queueActorValueLabel(int arg0, int arg1, int arg2, int arg3);

int vs_battle_renderBattleAbilityTimingResult(int arg0);

int vs_battle_queueChainCount(int arg0);

int vs_battle_queueActorStatusLabels(int arg0, int arg1, int arg2, int arg3);

int vs_battle_queueActorStatusLabel(int arg0, int arg1, int arg2, int arg3);

INCLUDE_RODATA("build/src/BATTLE/BATTLE.PRG/nonmatchings/2842C", vs_battle_markerFrameScreenCorners);

INCLUDE_RODATA("build/src/BATTLE/BATTLE.PRG/nonmatchings/2842C", vs_battle_markerFrameTexCoords);

INCLUDE_RODATA("build/src/BATTLE/BATTLE.PRG/nonmatchings/2842C", vs_battle_markerIconOffsets);

INCLUDE_RODATA("build/src/BATTLE/BATTLE.PRG/nonmatchings/2842C", vs_battle_labelCaptionRects);

INCLUDE_RODATA("build/src/BATTLE/BATTLE.PRG/nonmatchings/2842C", vs_battle_statusLabelLayouts);

INCLUDE_RODATA("build/src/BATTLE/BATTLE.PRG/nonmatchings/2842C", vs_battle_statusLabelColors);

INCLUDE_RODATA("build/src/BATTLE/BATTLE.PRG/nonmatchings/2842C", vs_battle_statChangeFirstWordRects);

INCLUDE_RODATA("build/src/BATTLE/BATTLE.PRG/nonmatchings/2842C", vs_battle_statChangeSecondWordRects);

INCLUDE_RODATA("build/src/BATTLE/BATTLE.PRG/nonmatchings/2842C", vs_battle_valueLabelDecimalFormat);

#ifdef ROOD_PC
/* PC_CLASSIC: a word over an actor (MISS or a combat label) for the classic layer
 * (classic_hook.h): the draw the label loop chose and its inputs, copied before it runs.
 */
#define PC_ACTOR_WORD(miss, call)                                                                       \
    do {                                                                                                \
        pc_classic_actor_word pc_word = { label, miss, label->frame, label->value, label->colorFlags & 1 };    \
        PC_CLASSIC(PC_CLASSIC_SITE_ACTOR_WORD, &pc_word, screen[0], screen[1], call);                  \
    } while (0)
#endif

void vs_battle_updateAndDrawFloatingLabels(void);

void vs_battle_placeActorValueLabel(short* pos, D_800F1BAC_t* label);

void vs_battle_advanceFloatingLabelQueue(D_800F1BAC_t* arg0);

void vs_battle_drawActorValueLabel(int x, int y, D_800F1BAC_t* p);

int vs_battle_drawValueLabelCaption(int x, int y, D_800F1BAC_t* p);

void vs_battle_drawLockedFloatingLabel(int arg0, int arg1, D_800F1BAC_t* arg2);

void vs_battle_drawActorStatusLabel(int x, int y, D_800F1BAC_t* p);

void vs_battle_drawStatusRemovalMarker(int arg0, int arg1, int arg2);

#ifdef ROOD_PC
/* ui_text font (pc/src/ui_text.c): the status words' packets, set as words. */
extern void pc_text_status(const void* first, const void* end) __attribute__((weak));
#define PC_TEXT_STATUS(call)                                                     \
    do {                                                                         \
        void* pc_first = vs_scratch_menu()->primitiveCursor;                                        \
        call;                                                                    \
        if (pc_text_status)                                                      \
            pc_text_status(pc_first, vs_scratch_menu()->primitiveCursor);                           \
    } while (0)
#else
#define PC_TEXT_STATUS(call) call
#endif

void vs_battle_drawAbilityTimingResult(int x, int y, D_800F1BAC_t* p);

void vs_battle_drawChainCount(int x, int y, D_800F1BAC_t* p);

void vs_battle_setActorMarkersHidden(int arg0);

void vs_battle_setActorMarker(int arg0, int arg1);

#ifdef ROOD_PC
/* PC_CLASSIC: what vs_battle_drawActorMarker decided, as it decides it, for the classic layer
 * (classic_hook.h). Defined in hud_bridge.c: vs_battle_drawActorMarkers's Zig port hands it to the site too. */
extern pc_classic_emote pc_emote_record;
#endif

void vs_battle_drawActorMarker(int actor, int kind);

int vs_core_mathAddPackedScreenCoordinates(int arg0, int arg1);

void vs_battle_drawActorMarkers(void);

void* vs_battle_reserveFloatingLabel(void);

void vs_battle_compactFloatingLabels(int arg0);

void vs_battle_removeFloatingLabel(int arg0);

void vs_battle_drawDirectionalGroundMarker(SVECTOR* position, int direction);

int vs_battle_queueEquipmentStatChangeLabel(int arg0, int arg1, int arg2);

void vs_battle_drawEquipmentStatChange(int x, int y, D_800F1BAC_t* p);

void vs_battle_showAbilityTimingCue(int arg0);

void vs_battle_drawAbilityTimingCue(void);

void vs_battle_activateQueuedEquipmentStatLabels(void);

void vs_battle_suppressAshleyStatusLabels(void);

#ifdef ROOD_PC
#include "pc/src/room_callbacks.inc"
#include "pc/src/snapshot.h"

/* Defined here: the slots mix words with a pointer, so they cannot be an LP64 import. */
vs_battle_objectData vs_battle_objectDataSlots[16];
/* (places in a save state: a slot's destination, and its data, an address in the heap or another slot's number) */
PC_SNAPSHOT_FIELD_POINTERS(vs_battle_objectDataSlots[0].destination, 16, sizeof(vs_battle_objectData));
PC_SNAPSHOT_FIELD_IDS_OR_POINTERS(vs_battle_objectDataSlots[0].dataAddr, 16, sizeof(vs_battle_objectData));
#endif
