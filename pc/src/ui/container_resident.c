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
static int pending;               /* a package filled from the store: its section's digest, for the sidecar */
static unsigned long long pending_digest;
static const pc_store* pending_store; /* the store the package was filled from (the bigger bag adds to a copy) */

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

void pc_resident_loaded(int port, int file, const void* section)
{
    char path[1024];

    have_staged = 0;
    pc_store_load_for_card(pc_store_resident(), section,
        pc_memory_card_sidecar_path(port, file, path, sizeof path) ? path : NULL);
    pc_store_resident()->valid = 1;
    key_now();
}

pc_store* pc_resident_save_begin(void) { return have_staged ? &staged : pc_resident_get(); }

void pc_resident_save_fill(pc_store* s, void* section)
{
    pc_store_to_card(s, section);
    pending_store = s;
    pending_digest = pc_store_digest(section);
    pending = 1;
}

void pc_resident_saved(int port, int file)
{
    char path[1024];
    pc_store* s = pc_store_resident();

    if (have_staged) { /* the save that carries what the menu made is on the card: it is the journey's container now */
        pc_store_copy(s, &staged);
        have_staged = 0;
        key_now();
    }
    /* the image just written was packaged from the store (rekeyed after the package) */
    if (pending && s->valid && pc_memory_card_sidecar_path(port, file, path, sizeof path))
        pc_store_write_sidecar(pending_store ? pending_store : s, pending_digest, path);
    pending = 0;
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
