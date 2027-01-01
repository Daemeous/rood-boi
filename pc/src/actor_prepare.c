#include "pc/src/fixed_angle.h"
/* Host-only actor transform preparation, recovered from the retained decomp
 * candidate r12-d/b28/v12.c (see docs/decomp-blockers.md). The original matching
 * build keeps its assembly. This source is not claimed to match the PS1 binary;
 * validate rendered actors and less common animation branches as the port grows. */
#include "common.h"
#include "actor_model_state.h"
#include <rand.h>
#include <abs.h>
#include "pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/3A1A0.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/44F14.h"
#include "pc/src/game/SLUS_010.40/main.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/30DB0.h"
#include "pc/src/psx_types.h"
#include "pc/src/gte_value.h"
#include "pc/src/actor_rim.h"
#include "pc/src/photo_actor_pose.h"
#include "pc/src/native_model/native_model_formats.h"
#include "pc/src/images.h"
extern void pc_object_native_image(pc_image image); /* actor_native.c */

/* The actor record's first member: the body (position, facing, model, tint). */
#define ACTOR_BODY(a) (((const vs_actors_RecordAppearance*)(a))->instance)
/* The actor's size (4096 = full), the scale its root offset and bones are drawn at. */
#define ACTOR_SIZE(a) (((const vs_actors_RecordAppearance*)(a))->scale)


typedef struct {
    char prefix[0x30];
    CVECTOR color;
    u_short tpage;
    u_short palette;
    u_short reserved38;
    u_short angleX, angleY;
    char padding[0xE];
    SVECTOR translation;
    SVECTOR offset;
    /* real pointers, packed into the slots the PS1 layout gave them (the scratchpad's overlays keep their offsets):
     * parent takes the 4 bytes of the old pad60, model the 4 bytes of tail padding */
    MATRIX* parent __attribute__((packed, aligned(4)));
    MATRIX matrix;
    SVECTOR rotation;
    VECTOR scale;
    vs_actors_ShpModel* model __attribute__((packed, aligned(4)));
} actorTransformScratch;
/* (its pointers are the block's two pointer slots, which a save state names: scratch.h vs_xform_links_t) */
_Static_assert(__builtin_offsetof(actorTransformScratch, parent) == __builtin_offsetof(vs_xform_links_t, parent) &&
    __builtin_offsetof(actorTransformScratch, model) == __builtin_offsetof(vs_xform_links_t, model), "the block's pointer slots");
PSX_ASSERT_SIZE(actorTransformScratch, 0xa4);
extern void* memcpy(void*, const void*, __SIZE_TYPE__);
extern struct {
    char prefix[0x1800];
    MATRIX boneMatrices[42];
    VECTOR boneScales[42];
} vs_actors_modelRenderContext;
extern MATRIX vs_actors_skeletonPose[];

/* Armature tags 3 through 6 select the four joint slots. */
_Static_assert(__builtin_offsetof(D_800F4538_t, jointSlots)
    == __builtin_offsetof(vs_actors_RecordAppearance, shadowBlend.radiusExpandDelta)
        + 3 * sizeof(vs_actors_JointSlot), "actor spin slot layout");

extern char vs_actors_forceTransitionBlend;
void vs_core_mathBuildEulerRotationMatrixQuadrant(SVECTOR*, MATRIX*);
void vs_core_mathPremultiplyRotationMatrix(MATRIX*, MATRIX*);
void vs_core_mathScaleMatrixColumns(MATRIX*, VECTOR*);
int vs_render_projectModelVertices(void*, MATRIX*, int, void*);
short vs_event_eventPlaybackState(void);
void vs_render_drawModelFlatPolygonsWithOverrides(void*, void*, void*, void*);
void vs_render_drawModelFlatPolygons(void*, void*, void*, void*);
void vs_render_drawModelGouraudPolygons(void*, void*, void*, void*);
void vs_render_drawActorGroundShadow(void*);
void vs_render_drawModelGouraudPolygonsWithOverrides(void*, void*, void*, void*);
void vs_field_sampleRoomGroundColor(int, int, void*, void*);
int vs_gte_rsqrt(int);

extern int pc_hw_active;
int pc_photo_view_far_scale(void)
{
    return vs_view.camera.farClip;
}

void pc_photo_actor_view(int eye[3], int angles[3])
{
    eye[0] = vs_view.camera.position.vx / ONE;
    eye[1] = vs_view.camera.position.vy / ONE;
    eye[2] = vs_view.camera.position.vz / ONE;
    angles[0] = vs_view.camera.angles.vx;
    angles[1] = vs_view.camera.angles.vy;
    angles[2] = vs_view.camera.angles.vz;
}

static void photo_bone_capture(photo_bone_pose* pose, const MATRIX* local, const SVECTOR* offset,
    int translation_parent, int rotation_parent)
{
    memcpy(pose->rotation, local->m, sizeof pose->rotation);
    pose->translation[0] = offset->vx;
    pose->translation[1] = offset->vy;
    pose->translation[2] = offset->vz;
    pose->translation_parent = translation_parent;
    pose->rotation_parent = rotation_parent;
    for (int axis = 0; axis < 3; ++axis) {
        pose->scale[0][axis] = 4096;
        pose->scale[1][axis] = 4096;
        pose->draw_scale[axis] = 4096;
    }
}

static inline void vs_actors_applyLockedBoneTransform(void* actorData, MATRIX* parent, int bone, int saved)
{
    D_800F4538_t* actor = actorData;
    actorTransformScratch* scratch = VS_XFORM(actorTransformScratch);
    MATRIX* matrix = &scratch->matrix;
    MATRIX* savedMatrix = &vs_actors_recordAppearance(actor)->lockedBoneMatrices[saved - 1];
    vs_gte_view view;
    vs_gte_result transformed;
    *matrix = *savedMatrix;
    vs_core_mathPremultiplyRotationMatrix(parent, matrix);
    view = vs_gte_view_of(parent, VS_GTE_NO_SCREEN);
    scratch->translation.vx = (u_short)savedMatrix->t[0];
    scratch->translation.vy = (u_short)savedMatrix->t[1];
    scratch->translation.vz = (u_short)savedMatrix->t[2];
    transformed = vs_gte_transform(&view, &scratch->translation);
    matrix->t[0] = transformed.mac[1];
    matrix->t[1] = transformed.mac[2];
    matrix->t[2] = transformed.mac[3];
    vs_actors_modelRenderContext.boneMatrices[bone] = *matrix;
    actor->bones[bone] = *matrix;
}

/* The pose state of the actor whose record `object` is (the body draws pass the record itself), by its names: the bone angle vectors and scale keys the decode leaves in the
 * blend pose, the actor's scale and its own turns (native_model.h pc_nm_actor_pose: what vs_actors_drawActorModel's chain reads, and what rood-studio's animation player
 * produces). 0 when `object` is not an actor's record. */
int pc_actor_pose_state(const void* object, pc_nm_actor_pose* state)
{
    for (int slot = 0; slot < 17; slot++) {
        const D_800F4538_t* actor = vs_actors_actorRecords[slot];
        if (!actor || (const void*)actor != object)
            continue;
        int bones = ACTOR_BODY(actor).nBones;
        state->bones = bones < 0 ? 0 : bones > 42 ? 42 : bones;
        for (int i = 0; i < state->bones; i++) {
            state->turns[i][0] = actor->blendPose.turns[i].vx, state->turns[i][1] = actor->blendPose.turns[i].vy, state->turns[i][2] = actor->blendPose.turns[i].vz;
            state->scale_keys[i][0] = (u_short)actor->blendPose.scaleKeys[i].vx, state->scale_keys[i][1] = (u_short)actor->blendPose.scaleKeys[i].vy,
            state->scale_keys[i][2] = (u_short)actor->blendPose.scaleKeys[i].vz;
        }
        state->actor_scale = ACTOR_SIZE(actor);
        state->rotation_x = ACTOR_BODY(actor).rotationX, state->facing = ACTOR_BODY(actor).facing, state->rotation_z = ACTOR_BODY(actor).rotationZ;
        return 1;
    }
    return 0;
}

/* The bone links of the actor whose record `object` is, drawn with `model` (the draw's own model block): each bone's parent, the
 * x offset it hangs at (minus the parent's length, as vs_actors_drawActorModel's chain reads it), whether the game placed it by a saved matrix
 * (a locked bone), and the world offset the draw is placed at (scratch->offset, whole units). The chain's translations, which the
 * game truncates to whole units at every link, are recomposed from this in float (actor_native.c). 0 when `object` is not an actor's
 * record or `model` is not the model of its draw. */
/* C's view of the on-disc armature record. The game and Zig keep the shared _armature_t layout. */
typedef struct {
    int length;
    u_char parentIndex;
    u_char reserved5;
    u_char tag;
    u_char limbIds;
    u_char auxiliaryTag;
    u_char reserved9;
    u_short jointInitValue;
    u_char poseLockSlot;
    u_char reserved[3];
} bone_link;
_Static_assert(sizeof(bone_link) == sizeof(_armature_t), "armature stride");
_Static_assert(__builtin_offsetof(bone_link, length) == __builtin_offsetof(_armature_t, length), "armature length");
_Static_assert(__builtin_offsetof(bone_link, parentIndex) == __builtin_offsetof(_armature_t, parentIndex), "armature parent");
_Static_assert(__builtin_offsetof(bone_link, auxiliaryTag) == __builtin_offsetof(_armature_t, auxiliaryTag), "armature tag");
_Static_assert(__builtin_offsetof(bone_link, poseLockSlot) == __builtin_offsetof(_armature_t, poseLockSlot), "armature pose lock");

/* An animation event that holds a bone (vs_actors_setActorBonePoseLock) runs after the frame's camera is set and before the frame's bones are
 * built: the bones it reads are the last frame's, in the last frame's camera. The original took a bone into the world with
 * vs_actors_readAttachmentMatrix, and held it up to 20 units (a large enemy's foot) from where it stood, by an amount that went with the camera:
 *  - out of this frame's camera: with the camera moving, off by its movement in the frame;
 *  - through the camera's rotation transposed, whose axes the fixed-point normalisation leaves up to a hundredth off unit length: off by
 *    that share of the bone's distance from the camera;
 *  - from the end of a chain that drops part of a unit at every link.
 * Here the bone is taken out of the view it was built in, by that matrix's inverse, at the sum of its links.
 *
 * vs_render_actorCameraMatrix (the original's, which nothing read) is the view the actors' bones are built in, part of the game's state;
 * bones_view is what it was before this frame's vs_render_prepareActorCameraMatrices: not state, that call sets it before any event reads it. */
extern MATRIX vs_render_actorCameraMatrix;
extern int vs_actors_readAttachmentMatrix(int actor, int bone, int* matrix, int* length);
static MATRIX bones_view __attribute__((section(".data.rood_host")));
/* While the frame's actors are posed (pc_actor_bones_view to pc_actor_bones_built): the actors whose bones are still the last frame's, by slot,
 * and BONES_HELD, the weapons and gimmicks, posed after them. 0 outside: all are in vs_render_actorCameraMatrix, so a loaded state needs none of it. */
#define BONES_HELD (1u << 31)
static unsigned bones_waiting __attribute__((section(".data.rood_host")));
void pc_actor_bones_view(const MATRIX* view)
{
    bones_view = vs_render_actorCameraMatrix;
    vs_render_actorCameraMatrix = *view;
    bones_waiting = ~0u;
}
void pc_actor_bones_built(void) { bones_waiting = 0; }

/* The place of `bone` in the view its actor's bones are in: from the root, or the held bone it hangs from, down the links. */
static void bone_place(const D_800F4538_t* actor, int bone, double place[3])
{
    const bone_link* armatures = (const bone_link*)ACTOR_BODY(actor).model->armatures;
    int at = bone;
    place[0] = place[1] = place[2] = 0;
    while (at > 0 && !armatures[at].poseLockSlot && armatures[at].parentIndex < at) {
        at = armatures[at].parentIndex;
        const short link = (short)-(int)(u_short)armatures[at].length; /* (the chain's (-length, 0, 0) is an SVECTOR: a short) */
        for (int a = 0; a < 3; a++)
            place[a] += link * (actor->bones[at].m[a][0] / 4096.0);
    }
    for (int a = 0; a < 3; a++)
        place[a] += actor->bones[at].t[a];
}

static int whole(double x) { return (int)__builtin_floor(x + 0.5); }

/* A loaded weapon's record: its bones' matrices (weapon_model.zig bones), then its rotation keys, of SVECTOR's stride. */
typedef struct __attribute__((may_alias)) {
    u_char beforeMatrices[__builtin_offsetof(vs_battle_wepModels_t, unkBoneInfo) - 4 * sizeof(MATRIX)];
    MATRIX matrices[4];
    SVECTOR bones[4];
} vs_actors_WeaponPoseRecord;
_Static_assert(__builtin_offsetof(vs_actors_WeaponPoseRecord, bones) ==
    __builtin_offsetof(vs_battle_wepModels_t, unkBoneInfo), "weapon pose offset");
_Static_assert(sizeof(((vs_actors_WeaponPoseRecord*)0)->bones) ==
    sizeof(((vs_battle_wepModels_t*)0)->unkBoneInfo), "weapon pose extent");

/* The same for bone `bone` of the weapon the actor in `slot` holds: from the place of the hand's bone it was built on. */
static void weapon_bone_place(const vs_battle_wepModels_t* weapon, const MATRIX* bones, int bone, double place[3])
{
    const D_800F4538_t* holder = vs_actors_actorRecords[weapon->actorId];
    const bone_link* armatures = (const bone_link*)((const vs_actors_ShpModel*)weapon->offsets)->armatures;
    const int* held = weapon->attachmentBone ? holder->bones[weapon->attachmentBone].t : NULL;
    for (int a = 0; a < 3; a++)
        place[a] = bones[bone].t[a];
    if (!held || held[0] != bones[0].t[0] || held[1] != bones[0].t[1] || held[2] != bones[0].t[2])
        return; /* (not built on the hand as it is) */
    double sum[3] = { 0, 0, 0 }, hand[3];
    for (int at = bone; at > 0;) {
        const int parent = armatures[at].parentIndex;
        if (parent >= at)
            return;
        at = parent;
        for (int a = 0; a < 3; a++)
            sum[a] += -(short)armatures[at].length * (bones[at].m[a][0] / 4096.0);
    }
    bone_place(holder, weapon->attachmentBone, hand);
    for (int a = 0; a < 3; a++)
        place[a] = hand[a] + sum[a];
}

/* Bone `bone` of the actor in `slot` in the world, as it was last built: its axes in the columns of `m`, its place in `at`. 0x40 to 0x42 are its
 * weapon's bones; a slot with no actor is a gimmick's (vs_actors_resolveBoneMatrix's numbers, without 0xFF, which is no bone). 0: there is none.
 *
 * No renderer and no view drawn is in it, so what the game keeps (an effect's place, a label's) may come from it. The picture's own place, a
 * fraction of a unit finer, is pc_actor_bone_drawn's (actor_native.c). */
static int bone_in_world(int slot, int bone, double m[3][3], double at[3])
{
    const D_800F4538_t* actor = vs_actors_actorRecords[slot];
    const MATRIX* built;
    double place[3];
    unsigned waiting = BONES_HELD;
    if (actor && (bone & 0xF0) == 0x40) {
        const vs_battle_wepModels_t* weapon = slot < 10 ? vs_battle_wepModels[slot * 2] : NULL;
        if (!weapon || !weapon->offsets || bone > 0x42 || weapon->actorId != slot)
            return 0;
        built = ((const vs_actors_WeaponPoseRecord*)weapon)->matrices;
        weapon_bone_place(weapon, built, bone - 0x3F, place);
        built += bone - 0x3F;
    } else if (actor) {
        if (bone < 0 || bone >= ACTOR_BODY(actor).nBones || !ACTOR_BODY(actor).model)
            return 0;
        built = &actor->bones[bone];
        bone_place(actor, bone, place);
        waiting = 1u << slot;
    } else {
        const D_800F45E0_t* gimmick = slot < 16 ? vs_field_gimmickInstances[slot] : NULL;
        if (!gimmick || bone < 0 || bone >= 42)
            return 0;
        built = (const MATRIX*)&gimmick->modelData + bone;
        for (int a = 0; a < 3; a++)
            place[a] = built->t[a];
    }
    const MATRIX* view = bones_waiting & waiting ? &bones_view : &vs_render_actorCameraMatrix;
    double v[3][3], inverse[3][3];
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++)
            v[a][b] = view->m[a][b] / 4096.0;
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++) {
            int r = (b + 1) % 3, s = (b + 2) % 3, c = (a + 1) % 3, d = (a + 2) % 3;
            inverse[a][b] = v[r][c] * v[s][d] - v[r][d] * v[s][c];
        }
    double determinant = v[0][0] * inverse[0][0] + v[0][1] * inverse[1][0] + v[0][2] * inverse[2][0];
    if (determinant > -1e-6 && determinant < 1e-6) /* no view kept: a state saved before there was one, in its first frame */
        return 0;
    for (int a = 0; a < 3; a++) {
        at[a] = 0;
        for (int b = 0; b < 3; b++) {
            m[a][b] = 0;
            for (int k = 0; k < 3; k++)
                m[a][b] += inverse[a][k] * (built->m[k][b] / 4096.0) / determinant;
            at[a] += inverse[a][b] * (place[b] - view->t[b]) / determinant;
        }
    }
    return 1;
}

/* The same in the game's numbers, whole units and 4096ths; where there is none, what the game has. */
void pc_actor_bone_in_world(int slot, int bone, MATRIX* out)
{
    double m[3][3], at[3];
    if (!bone_in_world(slot, bone, m, at)) {
        int length;
        vs_actors_readAttachmentMatrix(slot, bone, (int*)out, &length);
        return;
    }
    for (int a = 0; a < 3; a++) {
        for (int b = 0; b < 3; b++)
            out->m[a][b] = (short)whole(m[a][b] * 4096);
        out->t[a] = whole(at[a]);
    }
}
/* The point `along` units out on the bone's own x axis, in whole units. 0: there is no such bone. */
int pc_actor_bone_point(int slot, int bone, int along, short out[3])
{
    double m[3][3], at[3];
    if (!bone_in_world(slot, bone, m, at))
        return 0;
    for (int a = 0; a < 3; a++)
        out[a] = (short)whole(at[a] + m[a][0] * along);
    return 1;
}

extern int pc_actor_subunit_offset(int index, int x, int y, int z, float out[3]); /* analog_move.c */
/* The fraction of a unit each actor's body was last drawn past the game's offset, and the position it was for, is kept by analog_move.c (this
 * unit's statics are the game's state, so not here): what its drop shadow and the weapon it holds (drawn after the
 * body, in the same frame) follow it with (pc_actor_drawn_fraction). */
extern void pc_actor_drawn_note(int slot, const int at[3], const float fraction[3], const float carried[3]); /* analog_move.c */
extern int pc_actor_drawn_get(int slot, const int at[3], int carried, float out[3]);
extern int pc_vertex_snap;

/* The part of a unit the game's root offset drops. The root bone hangs at the animation's root track (blendPose.turns[41], the doubled offset
 * of the root in the actor's own frame): the game halves it, scales it by the actor's size, turns it by the actor's rotation (the GTE's
 * 4096ths) and truncates, each to whole units (vs_actors_actorRootOffset, vs_actors_updateMotionAndLookAt), so the root of a walking
 * actor moves in whole units whatever the track does. Here the same sum is taken in float and `out` is what it has past the whole-unit
 * offset the game drew the root at (scratch->offset). Draw only: nothing of the game's is written, and it is a function of the actor's record
 * (the track, size, rotation and position) at the draw, so there is nothing to keep, rewind or void. Zeros for an actor drawn at another size
 * (the game's own two ways of reading it differ there) and when the sum is not within what truncation allows (3.5 units on an axis: the
 * offset is not this actor's root). Returns 1 when it adds anything. */
static int root_track_fraction(const D_800F4538_t* actor, const actorTransformScratch* scratch, float out[3])
{
    out[0] = out[1] = out[2] = 0;
    if (pc_vertex_snap || ACTOR_BODY(actor).scaleX != 0x1000 || ACTOR_BODY(actor).scaleY != 0x1000 || ACTOR_BODY(actor).scaleZ != 0x1000)
        return 0;
    SVECTOR rotation = { ACTOR_BODY(actor).rotationX, ACTOR_BODY(actor).facing, ACTOR_BODY(actor).rotationZ, 0 };
    MATRIX turn;
    vs_core_mathRotationYXZ(&rotation, &turn);
    const double track[3] = { actor->blendPose.turns[41].vx, actor->blendPose.turns[41].vy, actor->blendPose.turns[41].vz };
    const double size = ACTOR_SIZE(actor) / 4096.0 / 2.0 / 4096.0;
    const int at[3] = { ACTOR_BODY(actor).position.vx, ACTOR_BODY(actor).position.vy, ACTOR_BODY(actor).position.vz };
    const short offset[3] = { scratch->offset.vx, scratch->offset.vy, scratch->offset.vz };
    float result[3];
    for (int a = 0; a < 3; a++) {
        double exact = at[a] + size * (turn.m[a][0] * track[0] + turn.m[a][1] * track[1] + turn.m[a][2] * track[2]);
        double dropped = exact - offset[a];
        if (dropped > 3.5 || dropped < -3.5)
            return 0;
        result[a] = (float)dropped;
    }
    out[0] = result[0], out[1] = result[1], out[2] = result[2];
    return 1;
}
/* The pan (high half) and volume (low) an actor's sound is heard at: his root bone's place in the view the player sees (main.c pc_sound_seen).
 * Taken from his record, so with no view in it: the animation's events run before this frame's bones are built, and the last frame's are in the
 * game's view. An actor attached to another is where that one is. The game's own numbers (soundPosition, in its view) still decide whether a
 * random variant is drawn (vs_audio_playActorModelSound): the view drawn changes nothing in the game. */
extern vs_gte_result pc_sound_seen(SVECTOR* at);
extern void pc_sound_placed(int slot, const SVECTOR* at, int heard); /* dev_rpc.c */
int pc_actor_sound_heard(int slot)
{
    const D_800F4538_t* actor = vs_actors_actorRecords[slot];
    for (int i = 0; i < 17 && ACTOR_BODY(actor).isAttached && ACTOR_BODY(actor).attachParent < 17; i++) {
        const D_800F4538_t* parent = vs_actors_actorRecords[ACTOR_BODY(actor).attachParent];
        if (!parent)
            break;
        actor = parent;
    }
    SVECTOR rotation = { ACTOR_BODY(actor).rotationX, ACTOR_BODY(actor).facing, ACTOR_BODY(actor).rotationZ, 0 };
    MATRIX turn;
    vs_core_mathRotationYXZ(&rotation, &turn);
    const double size = ACTOR_SIZE(actor) / 4096.0 / 2.0 / 4096.0; /* (the track is the doubled offset) */
    const double track[3] = { actor->blendPose.turns[41].vx * size * ACTOR_BODY(actor).scaleY, actor->blendPose.turns[41].vy * size * ACTOR_BODY(actor).scaleZ,
        actor->blendPose.turns[41].vz * size * ACTOR_BODY(actor).scaleX };
    const short position[3] = { ACTOR_BODY(actor).position.vx, ACTOR_BODY(actor).position.vy, ACTOR_BODY(actor).position.vz };
    short root[3];
    for (int a = 0; a < 3; a++)
        root[a] = (short)(position[a] + (turn.m[a][0] * track[0] + turn.m[a][1] * track[1] + turn.m[a][2] * track[2]) / 4096.0);
    SVECTOR at = { root[0], root[1], root[2], 0 };
    vs_gte_result seen = pc_sound_seen(&at);
    int heard = vs_main_computeSfxPan(seen.sxy, (int)seen.sz);
    pc_sound_placed(slot, &at, heard);
    return heard;
}
/* `fraction`: the part of a unit the actor truly is past the whole-unit offset the game draws it at (analog_move.c pc_actor_subunit_offset: the
 * game's position, and the offset, stay whole) and the part the root track's whole-unit sum drops (root_track_fraction). */
/* Returns how many bones the skeleton has: past the mesh's `bones` come the ones without polygons, where the hands hold. */
int pc_actor_bone_links(const void* object, const void* model, int bones, int* parent, int* length, int* locked, int offset[3], float fraction[3])
{
    for (int slot = 0; slot < 17; slot++) {
        const D_800F4538_t* actor = vs_actors_actorRecords[slot];
        if (!actor || (const void*)actor != object)
            continue;
        pc_actor_drawn_note(slot, 0, 0, 0);
        actorTransformScratch* scratch = VS_XFORM(actorTransformScratch);
        const int all = ACTOR_BODY(actor).nBones;
        if (!model || (const void*)scratch->model != model || bones < 1 || bones > all || all > 42)
            return 0;
        const bone_link* armatures = (const bone_link*)scratch->model->armatures;
        for (int i = 0; i < all; i++) {
            int p = i ? armatures[i].parentIndex : 0;
            if (i && (p < 0 || p >= i))
                return 0;
            parent[i] = p;
            length[i] = i ? (short)-(int)(u_short)armatures[p].length : 0; /* (the chain's (-length, 0, 0) is an SVECTOR: a short) */
            locked[i] = i && armatures[i].poseLockSlot != 0;
        }
        offset[0] = scratch->offset.vx, offset[1] = scratch->offset.vy, offset[2] = scratch->offset.vz;
        pc_actor_subunit_offset(slot, ACTOR_BODY(actor).position.vx, ACTOR_BODY(actor).position.vy, ACTOR_BODY(actor).position.vz, fraction);
        const int at[3] = { ACTOR_BODY(actor).position.vx, ACTOR_BODY(actor).position.vy, ACTOR_BODY(actor).position.vz };
        /* the body is drawn past the offset by the actor's fraction and by what the root track drops (the shadow lies under the actor's own position, the
         * weapon it holds goes with the bones) */
        float root[3], carried[3];
        root_track_fraction(actor, scratch, root);
        for (int a = 0; a < 3; a++)
            carried[a] = fraction[a] + root[a];
        pc_actor_drawn_note(slot, at, fraction, carried);
        for (int a = 0; a < 3; a++)
            fraction[a] = carried[a];
        return all;
    }
    return 0;
}

/* The fraction of a unit actor `slot` was drawn past where the game puts it (zeros: where it says); `carried`: the bones' (what a weapon follows). */
static int fraction_of_slot(int slot, int carried, float out[3])
{
    out[0] = out[1] = out[2] = 0;
    if (slot < 0 || slot >= 17 || !vs_actors_actorRecords[slot])
        return 0;
    const short* position = &ACTOR_BODY(vs_actors_actorRecords[slot]).position.vx;
    const int at[3] = { position[0], position[1], position[2] };
    return pc_actor_drawn_get(slot, at, carried, out);
}
/* The follow camera's look-at is Ashley's position (x, z; y less 0x5A units) while it is within reach of it (vs_field_updateAshleyFollowCamera:
 * _snapLookAtToPosition sets it to the position exactly, zone clamp and distant-target steps aside), and the camera sits at a fixed offset from the
 * look-at: the camera is rigid on him. While that holds on an axis, the view is drawn that much further, by the fraction of a unit he is drawn past his
 * whole-unit position (out, units, world; the game's camera, its look-at and position, stay whole): the chase's filter is the identity there. A look-at
 * that is anywhere else on an axis (clamped to the zone, still catching up, another camera mode) gets 0 on it. Returns 0 when nothing is added. */
int pc_camera_follow_offset(const int look_at[4], float out[3])
{
    const D_800F4538_t* actor = vs_actors_actorRecords[0];
    out[0] = out[1] = out[2] = 0;
    if (!actor)
        return 0;
    const int at[3] = { ACTOR_BODY(actor).position.vx, ACTOR_BODY(actor).position.vy, ACTOR_BODY(actor).position.vz };
    float sub[3];
    if (!pc_actor_subunit_offset(0, at[0], at[1], at[2], sub))
        return 0;
    const int target[3] = { at[0] * 4096, at[1] * 4096 - 0x5A000, at[2] * 4096 };
    int any = 0;
    for (int a = 0; a < 3; a++)
        if (look_at[a] == target[a])
            out[a] = sub[a], any = 1;
    return any;
}
/* An actor's drop shadow (`actor` is its record) lies under the body: the body's fraction. */
int pc_actor_drawn_fraction(const void* actor, float out[3])
{
    for (int i = 0; i < 17; i++)
        if (vs_actors_actorRecords[i] && (const void*)vs_actors_actorRecords[i] == actor)
            return fraction_of_slot(i, 0, out);
    out[0] = out[1] = out[2] = 0;
    return 0;
}
/* A weapon or shield an actor holds (`weapon` is its record) goes with its holder. */
int pc_actor_weapon_fraction(const void* weapon, float out[3])
{
    for (int i = 0; i < 20; i++)
        if (vs_battle_wepModels[i] && (const void*)vs_battle_wepModels[i] == weapon)
            return fraction_of_slot(vs_battle_wepModels[i]->actorId, 1, out);
    out[0] = out[1] = out[2] = 0;
    return 0;
}

/* The actor that holds `weapon` (its record) and the bone it is held at; NULL: not a loaded weapon, or nobody's. */
const void* pc_actor_weapon_holder(const void* weapon, int* bone)
{
    for (int i = 0; i < 20; i++) {
        const vs_battle_wepModels_t* w = vs_battle_wepModels[i];
        if (w && (const void*)w == weapon && w->attachmentBone && w->actorId < 17)
            return *bone = w->attachmentBone, vs_actors_actorRecords[w->actorId];
    }
    return NULL;
}

/* The pose state of a loaded weapon's (or shield's) record by its names (native_model_formats.h pc_nm_weapon_pose): its scale, and for each bone the armature's parent, the
 * parent's length and the bone's turns from the bone info the loader keeps in the record. The weapon's bone chain (game/battle/weapon_model.zig) reads this and nothing
 * else of the record; rood-studio makes the same structure from the decoded file. 0 when `weapon` is not a loaded weapon record. */
int pc_weapon_pose_state(const void* weapon, pc_nm_weapon_pose* pose)
{
    for (int slot = 0; slot < 20; slot++) {
        const vs_battle_wepModels_t* w = vs_battle_wepModels[slot];
        if (!w || (const void*)w != weapon || !w->offsets)
            continue;
        const vs_actors_WeaponPoseRecord* record = (const void*)w;
        const vs_actors_ShpModel* model = (const vs_actors_ShpModel*)w->offsets;
        const bone_link* armatures = (const bone_link*)model->armatures;
        pose->bones = w->nBones > PC_NM_WEAPON_BONES ? PC_NM_WEAPON_BONES : w->nBones;
        pose->scale = w->scale;
        for (int i = 0; i < pose->bones; i++) {
            int parent = armatures[i].parentIndex;
            pose->parent[i] = parent;
            pose->parent_length[i] = i ? (short)armatures[parent].length : 0;
            pose->turns[i][0] = record->bones[i].vx;
            pose->turns[i][1] = record->bones[i].vy;
            pose->turns[i][2] = record->bones[i].vz;
        }
        return 1;
    }
    return 0;
}

/* The column the loader added to a loaded weapon record's texture coordinates ((slot & 1) * 64: pc_nm_weapon_texture_slot), 0 for any other model. */
int pc_weapon_texture_column(const void* weapon)
{
    for (int slot = 0; slot < 20; slot++)
        if (vs_battle_wepModels[slot] && (const void*)vs_battle_wepModels[slot] == weapon)
            return (slot & 1) * 64;
    return 0;
}

static void actor_body_tint(const vs_actors_RecordAppearance* appearance, const vs_actors_ModelDrawState* draw,
    int floor_lit, SVECTOR* offset, CVECTOR* tint)
{
    if (appearance->poseFlags & 0x100)
        return;
    if (!floor_lit) {
        tint->r = tint->g = tint->b = 0x80;
        return;
    }
    unsigned position = ((unsigned)appearance->instance.position.vz << 16)
        | (unsigned)appearance->instance.position.vx;
    vs_field_sampleRoomGroundColor((int)position, draw->currentTileLayer, tint, offset);
}

static u_char actor_tint_channel(u_char tint, signed char fade)
{
    int value = tint + fade * 4;
    return value < 0 ? 0 : value > 255 ? 255 : (u_char)value;
}

void vs_actors_drawActorModel(void* actorData, MATRIX* parent, char arg2)
{
    D_800F4538_t* actor = actorData;
    vs_actors_RecordAppearance* appearance = vs_actors_recordAppearance(actor);
    vs_actors_RecordAppearance* sourceAppearance;
    vs_actors_ModelDrawState* draw = (void*)&appearance->instance;
    vs_actors_ModelDrawState* sourceDraw;
    actorTransformScratch* scratch = VS_XFORM(actorTransformScratch);
    int _[2] __attribute__((unused));
    vs_actors_ModelGeometryCounts savedGeometry;
    int i;
    int value;
    int parentBone;
    int dx;
    int dz;
    int angle;
    int length;
    vs_view_t* frame;
    int blend;
    u_int flags;
    vs_gte_view view;
    vs_gte_result transformed;

    photo_bone_pose photo_bones[42] = {0};
    int photo_count = draw->geometry.boneCount;
    int capture_photo = pc_hw_active && photo_count > 0 && photo_count <= 42;

    scratch->model = appearance->instance.model;
    view = vs_gte_view_of(parent, VS_GTE_NO_SCREEN);
    scratch->translation = scratch->offset;
    transformed = vs_gte_transform(&view, &scratch->translation);
    scratch->rotation.vx = actor->blendPose.turns[0].vx >> 1;
    scratch->rotation.vy = actor->blendPose.turns[0].vy >> 1;
    scratch->rotation.vz = actor->blendPose.turns[0].vz >> 1;
    scratch->matrix.t[0] = transformed.mac[1];
    scratch->matrix.t[1] = transformed.mac[2];
    scratch->matrix.t[2] = transformed.mac[3];
    scratch->rotation.vx += appearance->instance.rotationX;
    scratch->rotation.vy += appearance->instance.facing;
    scratch->rotation.vz += appearance->instance.rotationZ;

    if (appearance->poseFlags & 0x200000) {
        if ((short)vs_event_eventPlaybackState() == 4 || draw->isFrozen) {
            if (arg2 == 0) {
                flags = appearance->poseFlags;
                if (!(flags & 0x400000)) {
                    value = appearance->paletteFadeState[0] + 1;
                    if (appearance->paletteFadeState[1] < value) {
                        appearance->poseFlags = flags | 0x400000;
                        value = appearance->paletteFadeState[1];
                    }
                } else {
                    value = appearance->paletteFadeState[0] - 1;
                    if (value < 0) {
                        appearance->poseFlags = flags & ~0x400000;
                        value = 0;
                    }
                }
                appearance->paletteFadeState[0] = value;
            }
        }
        scratch->rotation.vy += appearance->paletteFadeState[0] >> 1;
    }

    scratch->rotation.vx &= 0xFFF;
    scratch->rotation.vy &= 0xFFF;
    scratch->rotation.vz &= 0xFFF;
    scratch->rotation.pad = 0;
    vs_core_mathBuildEulerRotationMatrixQuadrant(&scratch->rotation, &scratch->matrix);
    if (capture_photo)
        photo_bone_capture(&photo_bones[0], &scratch->matrix, &scratch->translation, PHOTO_POSE_VIEW, PHOTO_POSE_VIEW);
    vs_core_mathPremultiplyRotationMatrix(parent, &scratch->matrix);

    if (!draw->isAttached) {
        scratch->scale.vx = appearance->scale;
        scratch->scale.vy = appearance->scale;
        scratch->scale.vz = appearance->scale;
        vs_core_mathScaleMatrixColumns(&scratch->matrix, &scratch->scale);
    }
    if (appearance->instance.scaleX != 0x1000 || appearance->instance.scaleY != 0x1000 || appearance->instance.scaleZ != 0x1000) {
        scratch->scale.vx = appearance->instance.scaleY;
        scratch->scale.vy = appearance->instance.scaleZ;
        scratch->scale.vz = appearance->instance.scaleX;
        vs_core_mathScaleMatrixColumns(&scratch->matrix, &scratch->scale);
    }
    if (capture_photo) {
        for (int axis = 0; axis < 3; ++axis)
            photo_bones[0].scale[0][axis] = draw->isAttached ? 4096 : appearance->scale;
        photo_bones[0].scale[1][0] = appearance->instance.scaleY;
        photo_bones[0].scale[1][1] = appearance->instance.scaleZ;
        photo_bones[0].scale[1][2] = appearance->instance.scaleX;
    }
    *vs_actors_skeletonPose = scratch->matrix;

    vs_actors_modelRenderContext.boneScales[0].vx = scratch->scale.vx = actor->blendPose.scaleKeys[0].vx;
    vs_actors_modelRenderContext.boneScales[0].vy = scratch->scale.vy = actor->blendPose.scaleKeys[0].vy;
    vs_actors_modelRenderContext.boneScales[0].vz = scratch->scale.vz = actor->blendPose.scaleKeys[0].vz;
    if (scratch->scale.vx != 64 || scratch->scale.vy != 64 || scratch->scale.vz != 64) {
        scratch->scale.vx <<= 6;
        scratch->scale.vy <<= 6;
        scratch->scale.vz <<= 6;
        vs_core_mathScaleMatrixColumns(&scratch->matrix, &scratch->scale);
    }
    if (capture_photo) {
        photo_bones[0].draw_scale[0] = actor->blendPose.scaleKeys[0].vx * 64;
        photo_bones[0].draw_scale[1] = actor->blendPose.scaleKeys[0].vy * 64;
        photo_bones[0].draw_scale[2] = actor->blendPose.scaleKeys[0].vz * 64;
    }
    actor->bones[0] = scratch->matrix;
    scratch->translation.vx = scratch->translation.vy = 0;

    const bone_link* armatures = (const bone_link*)scratch->model->armatures;
    for (i = 1; i < draw->geometry.boneCount; ++i) {
        value = armatures[i].poseLockSlot;
        if (value != 0) {
            vs_actors_applyLockedBoneTransform(actor, parent, i, value);
            if (capture_photo)
                photo_bone_capture(&photo_bones[i], &appearance->lockedBoneMatrices[value - 1],
                    &scratch->translation, PHOTO_POSE_VIEW, PHOTO_POSE_VIEW);
        } else {
            parentBone = armatures[i].parentIndex;
            scratch->parent = &actor->bones[parentBone];
            view = vs_gte_view_of(scratch->parent, VS_GTE_NO_SCREEN);
            length = (u_short)armatures[parentBone].length;
            scratch->translation.vy = 0;
            scratch->translation.vz = 0;
            scratch->translation.vx = -length;
            transformed = vs_gte_transform(&view, &scratch->translation);
            scratch->rotation.vx = actor->blendPose.turns[i].vx >> 1;
            scratch->rotation.vy = actor->blendPose.turns[i].vy >> 1;
            scratch->rotation.vz = actor->blendPose.turns[i].vz >> 1;
            value = armatures[i].auxiliaryTag;

            if (capture_photo && value >= 7) {
                photo_bones[i].view_tag = value;
                photo_bones[i].pitch = scratch->rotation.vx;
                photo_bones[i].pivot[0] = scratch->offset.vx;
                photo_bones[i].pivot[1] = scratch->offset.vy;
                photo_bones[i].pivot[2] = scratch->offset.vz;
            }
            switch (value) {
            case 0:
                break;
            case 1:
                scratch->rotation.vx -= scratch->angleX >> 1;
                scratch->rotation.vz += scratch->angleX >> 3;
                break;
            case 2:
                scratch->rotation.vx -= scratch->angleX >> 1;
                scratch->rotation.vy -= scratch->angleX >> 1;
                scratch->rotation.vz += scratch->angleX >> 3;
                if (scratch->angleX != 0) {
                    scratch->rotation.vy += scratch->angleY >> 3;
                } else {
                    scratch->rotation.vy -= scratch->angleY >> 3;
                }
                scratch->rotation.vz += scratch->angleY >> 2;
                break;
            case 3:
            case 4:
            case 5:
            case 6:
                if (draw->isFrozen) {
                    vs_actors_JointSlot* joint = (vs_actors_JointSlot*)&appearance->shadowBlend.radiusExpandDelta + value;
                    scratch->rotation.vx = joint->spin.angle += joint->spin.step;
                }
                break;
            case 7:
                frame = &vs_view;
                scratch->rotation.vx = frame->camera.angles.vx;
                scratch->rotation.vy = frame->camera.angles.vy - 0x400;
                scratch->rotation.vz = frame->camera.angles.vz;
            case 8:
            case 9:
                frame = &vs_view;
                dx = frame->camera.position.vx / ONE - scratch->offset.vx;
                dz = frame->camera.position.vz / ONE - scratch->offset.vz;
                if (dx == 0 && dz == 0) {
                    angle = 0;
                } else {
                    angle = -vs_core_mathAtan2Angle(dz, dx) & 0xFFF;
                }
                scratch->rotation.vy = angle;
                if (value == 8) {
                    dx = frame->camera.position.vx / ONE - scratch->offset.vx;
                    dz = frame->camera.position.vz / ONE - scratch->offset.vz;
                    dx *= dx;
                    if (dx < 0) {
                        dx = -dx;
                    }
                    dz *= dz;
                    if (dz < 0) {
                        dz = -dz;
                    }
                    dx = vs_gte_rsqrt(dx + dz);
                    dz = frame->camera.position.vy / ONE;
                    angle = scratch->offset.vy;
                    scratch->rotation.vz = vs_core_mathAtan2Angle(dz - angle, dx) & 0xFFF;
                } else {
                    scratch->rotation.vz = 0;
                }
                break;
            }

            scratch->matrix.t[0] = transformed.mac[1];
            scratch->matrix.t[1] = transformed.mac[2];
            scratch->matrix.t[2] = transformed.mac[3];
            scratch->rotation.vx &= 0xFFF;
            scratch->rotation.vy &= 0xFFF;
            scratch->rotation.vz &= 0xFFF;
            scratch->rotation.pad = 0;
            if (value >= 7) {
                vs_core_mathRotationYXZ(&scratch->rotation, &scratch->matrix);
                if (capture_photo) {
                    photo_bone_capture(&photo_bones[i], &scratch->matrix, &scratch->translation, parentBone, PHOTO_POSE_VIEW);
                    for (int axis = 0; axis < 3; ++axis)
                        photo_bones[i].scale[0][axis] = appearance->scale;
                    photo_bones[i].scale[1][0] = appearance->instance.scaleY;
                    photo_bones[i].scale[1][1] = appearance->instance.scaleZ;
                    photo_bones[i].scale[1][2] = appearance->instance.scaleX;
                }
                vs_core_mathPremultiplyRotationMatrix(parent, &scratch->matrix);
                scratch->scale.vx = appearance->scale;
                scratch->scale.vy = appearance->scale;
                scratch->scale.vz = appearance->scale;
                vs_core_mathScaleMatrixColumns(&scratch->matrix, &scratch->scale);
                scratch->scale.vx = appearance->instance.scaleY;
                scratch->scale.vy = appearance->instance.scaleZ;
                scratch->scale.vz = appearance->instance.scaleX;
                vs_core_mathScaleMatrixColumns(&scratch->matrix, &scratch->scale);
            } else {
                vs_core_mathBuildEulerRotationMatrixQuadrant(&scratch->rotation, &scratch->matrix);
                if (capture_photo)
                    photo_bone_capture(&photo_bones[i], &scratch->matrix, &scratch->translation, parentBone, parentBone);
                vs_core_mathPremultiplyRotationMatrix(&vs_actors_modelRenderContext.boneMatrices[parentBone], &scratch->matrix);
            }

            if (actor->blendPose.scaleKeys[i].vx == 64
                && actor->blendPose.scaleKeys[i].vy == 64
                && actor->blendPose.scaleKeys[i].vz == 64) {
                vs_actors_modelRenderContext.boneScales[i].vx = scratch->scale.vx =
                    vs_actors_modelRenderContext.boneScales[parentBone].vx;
                vs_actors_modelRenderContext.boneScales[i].vy = scratch->scale.vy =
                    vs_actors_modelRenderContext.boneScales[parentBone].vy;
                vs_actors_modelRenderContext.boneScales[i].vz = scratch->scale.vz =
                    vs_actors_modelRenderContext.boneScales[parentBone].vz;
            } else {
                scratch->scale.vx = vs_actors_modelRenderContext.boneScales[parentBone].vx;
                scratch->scale.vy = vs_actors_modelRenderContext.boneScales[parentBone].vy;
                scratch->scale.vz = vs_actors_modelRenderContext.boneScales[parentBone].vz;
                scratch->scale.vx *= actor->blendPose.scaleKeys[i].vx;
                scratch->scale.vy *= actor->blendPose.scaleKeys[i].vy;
                scratch->scale.vz *= actor->blendPose.scaleKeys[i].vz;
                scratch->scale.vx >>= 6;
                scratch->scale.vy >>= 6;
                scratch->scale.vz >>= 6;
                vs_actors_modelRenderContext.boneScales[i].vx = scratch->scale.vx;
                vs_actors_modelRenderContext.boneScales[i].vy = scratch->scale.vy;
                vs_actors_modelRenderContext.boneScales[i].vz = scratch->scale.vz;
            }
            if (capture_photo) {
                photo_bones[i].draw_scale[0] = scratch->scale.vx * 64;
                photo_bones[i].draw_scale[1] = scratch->scale.vy * 64;
                photo_bones[i].draw_scale[2] = scratch->scale.vz * 64;
            }
            *(vs_actors_modelRenderContext.boneMatrices + i) = scratch->matrix;
            if (scratch->scale.vx != 64 || scratch->scale.vy != 64
                || scratch->scale.vz != 64) {
                scratch->scale.vx <<= 6;
                scratch->scale.vy <<= 6;
                scratch->scale.vz <<= 6;
                vs_core_mathScaleMatrixColumns(&scratch->matrix, &scratch->scale);
            }
            actor->bones[i] = scratch->matrix;
        }
    }

    if (capture_photo)
        pc_photo_actor_pose(actor->bones, parent, photo_bones, photo_count);
    bones_waiting &= ~(1u << appearance->instance.slot);
    if (!draw->isVisible) {
        return;
    }
    if (appearance->instance.position.vy >= 256) {
        if (appearance->instance.slot == 0 || (short)vs_event_eventPlaybackState() != 4) {
            return;
        }
    }

    savedGeometry = draw->geometry;
    sourceAppearance = appearance;
    sourceDraw = draw;
    if (arg2 == 0) {
        scratch->model = appearance->instance.model;
        scratch->palette = appearance->clutA;
        scratch->reserved38 = appearance->clutB;
    } else {
        scratch->model = ACTOR_BODY(vs_actors_actorRecords[arg2]).model;
        sourceAppearance = vs_actors_recordAppearance(vs_actors_actorRecords[arg2]);
        sourceDraw = (void*)&sourceAppearance->instance;
        draw->geometry = sourceDraw->geometry;
        scratch->palette = sourceAppearance->clutA;
        scratch->reserved38 = sourceAppearance->clutB;
    }
    /* The page word of the texture slot the textured record names (both ways: sourceAppearance is the drawn record's own when arg2 is 0).
     * ROOD_PC: a record whose texture is unplaced (parse_shp.zig: no slot left) names slot 0 (the game's value), which is another's: its
     * draws read its own image's twin (actor_native.c), at that image's texel size (the shaders read it from the word); the page word's
     * place is not read for it. */
    int textured = arg2 != 0 ? arg2 : appearance->instance.slot, unplaced = pc_image_unplaced_of(textured);
    scratch->tpage = vs_render_legacyActorTextureSlots[sourceAppearance->textureSlot].tpage;
    if (unplaced) {
        scratch->tpage = (scratch->tpage & ~0x180) | (pc_image_unplaced_depth(textured) << 7);
        pc_object_native_image(unplaced);
    }

    blend = 0;
    if (vs_actors_forceTransitionBlend != 0 || sourceAppearance->instance.palettePulse.pulse.kind != 0) {
        blend = 1;
    }
    if ((unsigned)(sourceDraw->actionAnimationState - 4) < 5
        && sourceDraw->actionAnimationState != 6) {
        blend = 1;
    }
    if (sourceDraw->actionAnimationState == 15) {
        blend = 1;
    }
    /* The game's rim light (companionSlot 1, actor_rim.h): carried by the body's own native draw, never a copy. */
    if (arg2 == 0) {
        const D_800F4538_unk58_2* rimColor = &appearance->companionColor;
        const unsigned char rgb[3] = { rimColor->red, rimColor->green, rimColor->blue };
        const signed char offset[4] = { appearance->companionOffset.offsetX, appearance->companionOffset.offsetY,
            appearance->companionOffset.offsetZ, (signed char)appearance->companionOffset.depthBias };
        pc_actor_rim_begin(actor, actor->companionSlot == 1, rgb, offset);
    }
    if (vs_render_projectModelVertices(actor, actor->bones, -vs_main_nearClip << 2, scratch->model) == 0) {
        draw->isPreviewModel = 1;
        if (capture_photo) {
            unsigned texture = (unsigned)scratch->tpage | ((unsigned)scratch->palette << 16);
            if (draw->uvLayout) {
                pc_photo_actor_rejected(blend ? PHOTO_ACTOR_COLORED_OVERRIDES : PHOTO_ACTOR_COLORED,
                    actor, scratch->model, &draw->baseColor, texture);
            } else {
                CVECTOR color = sourceDraw->baseColor;
                if (sourceDraw->actionAnimationState < 4) {
                    CVECTOR tint = draw->tint;
                    actor_body_tint(appearance, draw, actor->floorLit, &scratch->offset, &tint);
                    color.r = actor_tint_channel(tint.r, sourceAppearance->fadeRed);
                    color.g = actor_tint_channel(tint.g, sourceAppearance->fadeGreen);
                    color.b = actor_tint_channel(tint.b, sourceAppearance->fadeBlue);
                }
                pc_photo_actor_rejected(blend ? PHOTO_ACTOR_FLAT_OVERRIDES : PHOTO_ACTOR_FLAT,
                    actor, scratch->model, &color, texture);
            }
        }
    } else {
        draw->isPreviewModel = 0;
        if (!draw->uvLayout) {
            actor_body_tint(appearance, draw, actor->floorLit, &scratch->offset, &draw->tint);
            if (sourceDraw->actionAnimationState < 4) {
                ((u_char*)&sourceAppearance->shadowBlend)[0] = draw->tint.r;
                ((u_char*)&sourceAppearance->shadowBlend)[1] = draw->tint.g;
                ((u_char*)&sourceAppearance->shadowBlend)[2] = draw->tint.b;
                sourceDraw->baseColor.r = actor_tint_channel(draw->tint.r, sourceAppearance->fadeRed);
                sourceDraw->baseColor.g = actor_tint_channel(draw->tint.g, sourceAppearance->fadeGreen);
                sourceDraw->baseColor.b = actor_tint_channel(draw->tint.b, sourceAppearance->fadeBlue);
            }
            if (blend) {
                vs_render_drawModelFlatPolygonsWithOverrides(
                    &vs_actors_modelRenderContext, actor, &sourceDraw->baseColor, scratch->model);
            } else {
                vs_render_drawModelFlatPolygons(
                    &vs_actors_modelRenderContext, actor, &sourceDraw->baseColor, scratch->model);
            }
        } else {
            if (draw->actionAnimationState < 4) {
                value = scratch->offset.vz;
                value <<= 16;
                vs_field_sampleRoomGroundColor(value | scratch->offset.vx, draw->currentTileLayer,
                    &scratch->color, &appearance->instance.position);
                length = scratch->color.r;
                value = (length >> 1) + 64;
                ((u_char*)&appearance->shadowBlend)[0] = value;
                length = scratch->color.g;
                value = (length >> 1) + 64;
                ((u_char*)&appearance->shadowBlend)[1] = value;
                length = scratch->color.b;
                value = (length >> 1) + 64;
                ((u_char*)&appearance->shadowBlend)[2] = value;
            }
            if (blend) {
                vs_render_drawModelGouraudPolygonsWithOverrides(&vs_actors_modelRenderContext, actor, &draw->baseColor, scratch->model);
            } else {
                vs_render_drawModelGouraudPolygons(&vs_actors_modelRenderContext, actor, &draw->baseColor, scratch->model);
            }
        }
    }
    pc_actor_rim_begin(NULL, 0, NULL, NULL);
    if (unplaced)
        pc_object_native_image(0);
    if (arg2 == 0 && draw->soundEnabled) {
        vs_render_drawActorGroundShadow(actor);
    }
    draw->geometry = savedGeometry;
}
