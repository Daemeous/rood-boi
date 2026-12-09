/* The resident container's glue for the game's code (container_resident.h). */
#include "common.h"
#include "../../../pc/src/game/SLUS_010.40/main.h"
#include "container_resident.h"

/* The container menu's working containers (vs_menu_inventoryStorage): 999 slots of every category, far more than the game's
 * heap holds. Not an overlay's static: MENU7 is reloaded when MENUD hands back, and an overlay's statics start again at every
 * load (overlay_modules.c); the heap block it was lived on. */
static vs_menu_inventoryStorage_t working;

vs_menu_inventoryStorage_t* pc_resident_working_storage(void) { return &working; }

static int key_valid;
static unsigned key_generation, key_slot_state;
static pc_store staged; /* what the container menu made, until the save that carries it is verified */
static int have_staged;
static void key_now(void)
{
    key_valid = 1;
    key_generation = (unsigned)vs_main_settings.saveFileGeneration;
    key_slot_state = (unsigned)vs_main_settings.slotState;
}

void pc_resident_rekey(void)
{
    if (pc_store_resident()->valid)
        key_now();
}

pc_store* pc_resident_get(void)
{
    pc_store* s = pc_store_resident();
    if (!s->valid || !key_valid || key_generation != (unsigned)vs_main_settings.saveFileGeneration
        || key_slot_state != (unsigned)vs_main_settings.slotState)
        return NULL;
    return s;
}

void pc_resident_invalidate(void)
{
    pc_store_reset(pc_store_resident());
    key_valid = 0;
}

void pc_resident_new_game(void)
{
    have_staged = 0;
    pc_store_clear(pc_store_resident());
    key_now();
}

void pc_resident_loaded(const pc_store* storage, const void* fallback)
{
    have_staged = 0;
    if (storage->valid)
        pc_store_copy(pc_store_resident(), storage);
    else
        pc_store_from_card(pc_store_resident(), fallback);
    pc_store_resident()->valid = 1;
    key_now();
}

pc_store* pc_resident_save_begin(void) { return have_staged ? &staged : pc_resident_get(); }

void pc_resident_saved(void)
{
    if (have_staged) {
        pc_store_copy(pc_store_resident(), &staged);
        have_staged = 0;
        key_now();
    }
}

void pc_resident_stage(const void* data, const void* indices)
{
    pc_store_from_work(&staged, data, indices);
    have_staged = 1;
}

void pc_resident_abandon(void) { have_staged = 0; }

pc_store* pc_resident_staged(void) { return have_staged ? &staged : NULL; }

int pc_resident_open(void* data, void* indices)
{
    pc_store* s = pc_resident_get();

    have_staged = 0;
    if (!s)
        return 0;
    pc_store_to_work(s, data, indices);
    return 1;
}
