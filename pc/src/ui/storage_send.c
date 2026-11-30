/* Sending the bag's items to the journey's container (storage_send.h). */
#include "common.h"
#include "../../../pc/src/game/SLUS_010.40/main.h"
#include "container_move.h"
#include "container_resident.h"
#include "storage_send.h"
#include "vs_encode.h"

static pc_bag bag(void)
{
    pc_bag b;
    b.items = &vs_main_inventory;
    b.order = &vs_main_inventoryIndices;
    return b;
}

extern int pc_qol_storage_anywhere; /* project_settings.cpp */

int pc_storage_extras(void) { return pc_qol_storage_anywhere != 0; }

int pc_storage_can_send(int category, int slot)
{
    pc_store* s = pc_resident_get();
    pc_bag b = bag();

    if (!s)
        return PC_MOVE_NO_STORE;
    return pc_move_can_store(s, &b, category, slot, 0);
}

int pc_storage_send(int category, int slot)
{
    pc_store* s = pc_resident_get();
    pc_bag b = bag();
    int r;

    if (!s)
        return PC_MOVE_NO_STORE;
    r = pc_move_to_store(s, &b, category, slot, 0, NULL);
    if (r == PC_MOVE_OK)
        vs_main_settings.containerEmpty = 0; /* (the container menu skips an empty container's load) */
    return r;
}

const char* pc_storage_label(void) { return "Send to storage"; }
const char* pc_storage_help(void) { return "Sends it to your storage container."; }

const char* pc_storage_reason(int reason)
{
    switch (reason) {
    case PC_MOVE_FULL: return "The storage has no room for it.";
    case PC_MOVE_EQUIPPED: return "An equipped item cannot be stored.";
    case PC_MOVE_ASSEMBLED: return "Store the weapon or shield instead.";
    case PC_MOVE_NO_STORE: return "No storage container is available.";
    case PC_MOVE_KEY: return "Key items cannot be stored.";
    case PC_MOVE_OK: return pc_storage_help();
    default: return "It cannot be stored.";
    }
}

/* the label in the game's text, capitals as its menus are; `indent`: the action lists' own indent code (0xFA 0x10) first */
static void encode_label(unsigned short* out, int cap, int indent)
{
    char upper[32];
    const char* from = pc_storage_label();
    int i;

    for (i = 0; from[i] && i < (int)sizeof upper - 1; ++i)
        upper[i] = from[i] >= 'a' && from[i] <= 'z' ? (char)(from[i] - 'a' + 'A') : from[i];
    upper[i] = 0;
    if (indent) {
        ((unsigned char*)out)[0] = 0xFA;
        ((unsigned char*)out)[1] = 0x10;
    }
    vs_encode(upper, (unsigned char*)out + (indent ? 2 : 0), cap - (indent ? 2 : 0), NULL);
}

void pc_storage_action_text(int reason, char** label, char** help)
{
    static unsigned short l[16], h[64];

    encode_label(l, (int)sizeof l, 1);
    vs_encode(pc_storage_reason(reason), (unsigned char*)h, (int)sizeof h, NULL);
    *label = (char*)l;
    *help = (char*)h;
}

char* pc_storage_menu_label(void)
{
    static unsigned short l[16];

    encode_label(l, (int)sizeof l, 0);
    return (char*)l;
}
