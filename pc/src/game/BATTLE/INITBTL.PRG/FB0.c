#include "pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/30DB0.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/3A1A0.h"
#include <libgte.h>
#include "gpu.h"

extern char vs_content_modelParsePass;
extern char _loadShpState;
extern char vs_content_legacySequenceParsePhase;
extern char vs_actors_sharedSequenceBankIndex;
extern char _loadEtmState;
extern char vs_actors_forceTransitionBlend;
extern char vs_actors_sharedSequenceBankTexturePages[];
extern void* vs_actors_sharedSequenceData[]; /* 30DB0.c: heap buffer pointers (8 bytes each on LP64) */
extern void* vs_actors_sequenceWorkBuffer;
extern char vs_actors_isActorUpdateComplete;
extern char vs_actors_pushedGimmickIndex;

void vs_actors_actorTextureSlotIds(void)
{
    VECTOR sp10;
    int i;

    vs_actors_forceTransitionBlend = 0;

    for (i = 0; i < 16; ++i) {
        vs_battle_objectDataSlots[i].dataType = 0;
    }

    /* The 24 texture slots: the page of each slot's texels and the palette rows (native_model's: the slots past the twelfth share the second row's) */
    for (i = 0; i < 24; ++i) {
        pc_nm_texture_slot place;
        int palette = i < 12 ? i : 1;
        pc_nm_actor_texture_slot(i, &place);
        vs_render_legacyActorTextureSlots[i].tpage = vs_texturePageKey(0, 0, place.page_x, place.page_y);
        vs_render_legacyActorTextureSlots[i].clut0 = vs_texturePaletteKey(768, pc_nm_actor_palette_row(palette, 0));
        vs_render_legacyActorTextureSlots[i].clut1 = vs_texturePaletteKey(768, pc_nm_actor_palette_row(palette, 1));
        vs_render_legacyActorTextureSlots[i].refCount = 0;
    }

    for (i = 0; i < 17; ++i) {
        vs_actors_actorRecords[i] = NULL;
    }

    vs_actors_primarySequenceBuffer = vs_main_allocHeap(0x7800);
    vs_actors_sequenceWorkBuffer = vs_main_allocHeap(0x4800);

    for (i = 0; i < 20; ++i) {
        pc_nm_texture_slot place;
        int palette_x, palette_y;
        pc_nm_weapon_texture_slot(i, &place);
        pc_nm_weapon_palette_at(i, &palette_x, &palette_y);
        vs_battle_wepTextures[i].tpage = vs_texturePageKey(1, 0, place.page_x, place.page_y);
        vs_battle_wepTextures[i].clut0 = vs_texturePaletteKey(palette_x, palette_y);
        vs_battle_wepTextures[i].refCount = 0;
    }

    for (i = 0; i < 20; ++i) {
        vs_battle_wepModels[i] = NULL;
    }

    for (i = 0; i < 2; ++i) {
        vs_battle_commonWepBuffs[i] =
            vs_main_allocHeap(sizeof *vs_battle_commonWepBuffs[i]);
    }

    for (i = 0; i < 16; ++i) {
        vs_field_gimmickInstances[i] = NULL;
    }

    vs_actors_sharedSequenceBankIndex = 0;
    vs_actors_sharedSequenceBankTexturePages[0] = 0;
    vs_actors_sharedSequenceBankTexturePages[1] = 0;
    vs_actors_sharedSequenceBankTexturePages[2] = 0;
    vs_actors_sharedSequenceData[0] = 0;
    vs_actors_sharedSequenceData[1] = 0;
    vs_actors_sharedSequenceData[2] = 0;
    vs_content_legacySequenceParsePhase = 0;
    _loadEtmState = 0;
    vs_actors_forceTransitionBlend = 0;
    vs_content_modelParsePass = 0;
    vs_battle_loadObjectDataState = 0;
    _loadShpState = 0;
    vs_actors_sharedSequenceBankIndex = 0;
    sp10.vx = 0x1000;
    sp10.vy = 0x1000;
    sp10.vz = 0x1000;
    vs_actors_setRoomActorScale(&sp10);
    vs_actors_pushedGimmickIndex = 0;
    vs_actors_isActorUpdateComplete = 0;
}
