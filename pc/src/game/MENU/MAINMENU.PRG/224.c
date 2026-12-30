#include "224.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/2842C.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/30DB0.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/3A1A0.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/40564.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/44F14.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/4A0A8.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "pc/src/weapon_records.h"

void vs_menu_frameworkLoadActorPreview(int arg0)
{
    vs_menu_frameworkCloneActorPreview(arg0);
    vs_menu_frameworkResetActorPreviewPose();

    vs_actors_actorRecords[1]->instance.weaponDrawn = 1;

    vs_actors_playActorAnimation(1, 1, 0, 0);
}

void vs_menu_frameworkCloneActorPreview(int arg0)
{
    /* The object loader copies placement even for a preview clone. */
    vs_battle_objectData sp10 = { 0 };
    D_800F4538_t* temp_s0;
    D_800F4538_t* temp_s2;
    int i;
    D_800F4538_t* temp_s3;
    void* temp_v0;

    temp_s2 = vs_actors_actorRecords[arg0];
    temp_s3 = VS_HEAP_SIZED(D_800F4538_t, VS_OBJECT_REGION);
    sp10.dataType = 2;
    sp10.index = 1;
    sp10.modelId = temp_s2->modelId;
    sp10.dataAddr = arg0;
    sp10.destination = temp_s3;
    sp10.actorId = 0xFF;
    sp10.variant = temp_s2->instance.variant;
    sp10.material = 0;

    vs_battle_populateDataSlot(&sp10);

    if (temp_s2->companionSlot >= 2) {
        temp_s0 = vs_actors_actorRecords[temp_s2->companionSlot];
        temp_v0 = VS_HEAP_SIZED(D_800F4538_t, VS_OBJECT_REGION);
        sp10.dataType = 2;
        sp10.index = 16;
        sp10.modelId = temp_s0->modelId;
        sp10.dataAddr = temp_s2->companionSlot;
        sp10.destination = temp_v0;
        sp10.actorId = 1;
        sp10.asset.attachmentSlot = 0xFC;
        sp10.variant = temp_s2->instance.variant;
        sp10.material = 0;

        vs_battle_populateDataSlot(&sp10);
    }

    for (i = 0; i < 2; ++i) {
        vs_battle_wepModels_t* temp_s0 = PC_WEAPON_RECORD((temp_s2->instance.slot * 2) + i); /* (none past slot 9) */
        if (temp_s0 != 0) {
            temp_v0 = VS_HEAP_NEW(vs_battle_wepModels_t);
            sp10.dataType = 4;
            sp10.index = i + 2;
            sp10.modelId = temp_s0->modelId;
            sp10.dataAddr = arg0 * 2 + i;
            sp10.destination = temp_v0;
            sp10.actorId = 1;
            sp10.asset.attachmentSlot = temp_s0->attachmentSlot;
            sp10.material = temp_s0->material;
            vs_battle_populateDataSlot(&sp10);
        }
    }

    while (vs_battle_processObjectDataQueue() != 0)
        ;

    temp_s3->commonSequence = temp_s2->commonSequence;

    if (temp_s2->instance.slot == 0) {
        temp_s3->battleSequence = VS_HEAP_BYTES(seq_file, 0x7800);

        vs_content_copyWeaponSequence(temp_s3->battleSequence, temp_s2->battleSequence);
    } else {
        temp_s3->battleSequence = temp_s2->battleSequence;
    }

    temp_s3->sequenceModelId = temp_s2->sequenceModelId;
    temp_s3->commonEntryCount = temp_s2->commonEntryCount;
    temp_s3->commonAnimationCount = temp_s2->commonAnimationCount;
}

typedef struct {
    u_int unk0_0 : 8;
    u_int unk0_8 : 8;
    u_int unk0_16 : 8;
    u_int unk0_24 : 8;
} D_800F4538_unk58_3;

void vs_menu_frameworkResetActorPreviewPose(void)
{
    D_800F4538_unk58_2 sp10;
    int new_var;
    D_800F4538_unk58_3 sp18;
    D_800F4538_t* temp_s0;
    int i;

    temp_s0 = vs_actors_actorRecords[1];

    for (i = 0; i < 2; ++i) {
        if (vs_battle_unusedGlobal1[i] != NULL) {
            vs_battle_unusedGlobal1[i]->opaque8 |= 0x10;
        }
    }

    vs_actors_resetActorMotionState(1, i);

    vs_actors_recordAppearance(temp_s0)->instance.position.vx = 0;
    vs_actors_recordAppearance(temp_s0)->instance.position.vy = 0;
    vs_actors_recordAppearance(temp_s0)->instance.position.vz = 0;
    temp_s0->rootKeyPinned = 0;
    vs_actors_recordAppearance(temp_s0)->instance.skip = 0;
    vs_actors_recordAppearance(temp_s0)->instance.soundEnabled = 0;
    sp10.red = -1;
    sp10.green = -1;
    sp10.blue = -1;

    sp18.unk0_0 = 2;
    sp18.unk0_8 = 254;
    sp18.unk0_16 = 2;
    sp18.unk0_24 = 16;

    if (vs_actors_actorRecords[16] == NULL) {
        vs_battle_setActorEdgeHighlight(1, 1, (D_800F4538_unk58_2*)&sp18, &sp10);
    } else {
        vs_actors_recordAppearance(vs_actors_actorRecords[16])->instance.skip = 0;
    }

    sp10.red = 0;
    sp10.green = 0;
    sp10.blue = 0;

    vs_actors_setActorFadeParameters(1, &sp10);
    vs_actors_setActorTint(1, 0);

    temp_s0->floorLit = 0;
}

void vs_menu_frameworkReleaseActorPreview(void)
{
    void* sp10[2];
    void* temp_s1;

    temp_s1 = vs_actors_actorRecords[1];
    sp10[0] = vs_battle_wepModels[2];
    sp10[1] = vs_battle_wepModels[3];

    vs_content_releaseActorModel(1);
    vs_main_freeHeap(temp_s1);

    temp_s1 = vs_actors_actorRecords[16];

    if (temp_s1 != NULL) {
        vs_content_releaseActorModel(0x10);
        vs_main_freeHeap(temp_s1);
    }

    if (sp10[0] != NULL) {
        vs_main_freeHeap(sp10[0]);
    }

    if (sp10[1] != NULL) {
        vs_main_freeHeap(sp10[1]);
    }
}

int vs_menu_frameworkDrawActorPreview(MATRIX* cameraMatrices)
{
    /* the menu's actor preview lives in actor record 1 */
    D_800F4538_t* actor = vs_actors_actorRecords[1];

    if (actor == NULL) {
        return -1;
    }

    vs_actors_RecordAppearance* appearance = vs_actors_recordAppearance(actor);
    if (appearance->instance.nBones == 0) {
        return -1;
    }

    if (appearance->instance.skip) {
        return -1;
    }

    vs_render_prepareActorCameraMatrices(cameraMatrices);

    /* frames per step: the game's tick speed, halved */
    actor->framesPerStep = vs_gametime_tickspeed / 2;

    if (appearance->instance.freeze) {
        vs_actors_stepTextureScrolling(actor);
        vs_actors_updateActorAnimationBlend(actor);
    } else {
        vs_actors_actorRootOffset(actor);
    }

    vs_actors_drawActorModel(actor, cameraMatrices, 0);

    /* A companion (actor record 16, a second body) scrolls its own textures and is drawn after the body. companionSlot 1,
     * the rim light vs_menu_frameworkResetActorPreviewPose gives the preview (vs_battle_setActorEdgeHighlight: a copy of
     * the body drawn offset and behind it, flat in companionColor), is drawn by the native renderer on the body itself
     * (actor_rim.c): no copy. */
    if (actor->companionSlot > 1) {
        vs_actors_stepTextureScrolling(vs_actors_actorRecords[16]);
        /* offset the ordering table for the companion's depth, then restore it */
        int companionDepth = (appearance->companionOffset.depthBias * 4) + 0xC0;
        vs_scratch_menu()->orderingTable += companionDepth;

        applyVector(&appearance->instance.position, appearance->companionOffset.offsetX, appearance->companionOffset.offsetY,
            appearance->companionOffset.offsetZ, +=);

        vs_actors_updateMotionAndLookAt(actor, actor->companionSlot);
        vs_actors_drawActorModel(actor, cameraMatrices, actor->companionSlot);

        int companionDepthRestore = (appearance->companionOffset.depthBias * 4) + 0xC0;
        vs_scratch_menu()->orderingTable -= companionDepthRestore;

        applyVector(&appearance->instance.position, appearance->companionOffset.offsetX, appearance->companionOffset.offsetY,
            appearance->companionOffset.offsetZ, -=);
    }

    if (appearance->instance.isCulled) {
        return -2;
    }

    /* The preview's two weapon models live in slots 2 and 3, on the bones of the last draw: a companion's, moved by its
     * offset (taken back off for the weapons), else the body's own. */
    int companionDrawn = actor->companionSlot > 1;
    int offsetX = companionDrawn ? appearance->companionOffset.offsetX : 0;
    int offsetY = companionDrawn ? appearance->companionOffset.offsetY : 0;
    int offsetZ = companionDrawn ? appearance->companionOffset.offsetZ : 0;
    for (int weaponIndex = 0; weaponIndex < 2; ++weaponIndex) {
        vs_battle_wepModels_t* weapon = vs_battle_wepModels[weaponIndex + 2];

        if (weapon != NULL && weapon->shown) {
            MATRIX* bone = &actor->bones[weapon->attachmentBone];

            bone->t[0] -= offsetX;
            bone->t[1] -= offsetY;
            bone->t[2] -= offsetZ;

            vs_actors_buildWeaponBoneChain(weapon, bone);

            bone->t[0] += offsetX;
            bone->t[1] += offsetY;
            bone->t[2] += offsetZ;
        }
    }

    return 0;
}

static int vs_field_measureTileStack(int arg0, int arg1, int* arg2)
{
    int i;
    int var_t2 = 0;
    int ret = 0;
    D_800F45E0_t** var_t0 = vs_field_gimmickInstances;

    for (i = 0; i < 16; ++i) {
        D_800F45E0_t* temp_v1 = var_t0[i];
        if ((var_t0[i] != 0)
            && ((((!var_t0[i]->unk8_0) && (!temp_v1->unk9_0)) && (temp_v1->mode == 0))
                && (temp_v1->tileX == arg0))
            && (temp_v1->tileZ == arg1)) {
            if (temp_v1->modelData.object.info.stackState == 2) {
                ret = 1;
            } else {
                var_t2 -= 0x80;
            }
        }
    }

    *arg2 = var_t2;
    return ret;
}

static int vs_field_isGimmickWithinHeightBand(int arg0, int arg1, int arg2) __attribute__((unused));
static int vs_field_isGimmickWithinHeightBand(int arg0, int arg1, int arg2)
{
    int i;
    D_800F45E0_t** var_t0 = vs_field_gimmickInstances;
    int new_var = arg2 + 0x80;

    for (i = 0; i < 16; ++i) {
        D_800F45E0_t* temp_v1 = var_t0[i];

        if (var_t0[i] && !var_t0[i]->unk8_0 && !temp_v1->unk9_0
            && (temp_v1->tileX == arg0) && (temp_v1->tileZ == arg1)
            && (temp_v1->positionY >= arg2) && (new_var >= temp_v1->positionY)) {
            return 1;
        }
    }

    return 0;
}

void vs_menu_frameworkResetAshleyEquipmentPose(void)
{
    u_short* sp10;
    int i;
    int i_2;
    D_800F4538_t* temp_s1;

    temp_s1 = vs_actors_actorRecords[0];

    for (i = 0; i < 2; ++i) {
        vs_battle_wepModels_t* var_a0 = vs_battle_wepModels[i];

        if (var_a0 != 0) {
            if (vs_actors_recordAppearance(temp_s1)->instance.weaponDrawn) {
                var_a0->scale = 0x40;
                var_a0->shown = 1;
            } else {
                var_a0->scale = 0;
            }
        }
    }

    vs_field_refreshAshleyInteractionTile(temp_s1);

    i_2 = 1;

    if (vs_actors_recordAppearance(temp_s1)->instance.weaponDrawn) {
        i_2 = 101;
    }

    vs_actors_RecordAppearance* appearance = vs_actors_recordAppearance(temp_s1);
    temp_s1->animationId = i_2;
    temp_s1->actionLocked = 0;
    /* the animation table's identity (actor_animation.zig compares it): a token of its place, not its address */
    appearance->animationTableToken = (int)rood_address_token(vs_actors_findActorAnimationHeader(temp_s1, i_2, &sp10));
    appearance->animationRecord = vs_actors_lastResolvedSequenceIndex;
    appearance->animationFrameCount = *sp10;

    vs_actors_initializeActorAnimationPose(temp_s1, &temp_s1->pose);
    vs_actors_advanceSkeletalAnimation(temp_s1, &temp_s1->pose, 1);
    vs_main_memcpy(&temp_s1->blendPose, &temp_s1->pose, sizeof temp_s1->blendPose);

    temp_s1->pose.frame = 0;
    temp_s1->queuedAnimation = 0;
    appearance->blendFrameCount = 0;
    appearance->blendFrame = 0;
}

void vs_menu_frameworkQueueAshleyWeaponAnimations(int arg0)
{
    vs_battle_objectData sp10;

    vs_content_releaseActorSequence(0, 0);

    sp10.dataType = 7;
    sp10.index = 0;
    sp10.modelId = arg0;
    sp10.actorId = 0;

    vs_battle_populateDataSlot(&sp10);
}
