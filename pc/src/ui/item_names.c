/* Item and material names, and the item help texts, from the item catalog. */
#include "item_names.h"
#include "../ui_text.h"
#include "../asset_catalog.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../item_catalog.h"

#define MATERIAL_BASE 254 /* VS_ITEMNAME_BIN_INDEX_wood */
#define NAME_MAX_UTF8 (PC_ITEM_NAME_BYTES * 3 + 1)
#define HELP_MAX_UTF8 (PC_ITEM_HELP_BYTES * 3 + 1)

/* The whole of disc file `path` into a new buffer (*out, *out_size) through the asset catalog; 0 when it cannot be read. */
static int read_file(const char* path, unsigned char** out, unsigned* out_size)
{
    unsigned size = 0;
    unsigned char* data;
    if (!pc_asset_source_present()) {
        fprintf(stderr, "[ui] item text: cannot open the disc image\n");
        return 0;
    }
    data = pc_asset_load(path, &size);
    if (!data || !size) {
        free(data);
        return 0;
    }
    *out = data;
    *out_size = size;
    return 1;
}

const char* pc_ui_item_name(int id)
{
    static char names[PC_ITEM_NAME_COUNT][NAME_MAX_UTF8];
    if (id < 0 || id >= PC_ITEM_NAME_COUNT)
        return "";
    if (!names[id][0])
        pc_ui_text_decode((const unsigned char*)pc_item_name_text(id), PC_ITEM_NAME_BYTES,
            names[id], sizeof names[id]);
    return names[id];
}

const char* pc_ui_material_name(int material)
{
    return material > 0 ? pc_ui_item_name(material - 1 + MATERIAL_BASE) : "";
}

const char* pc_ui_item_help(int index)
{
    static char help[PC_ITEM_HELP_COUNT][HELP_MAX_UTF8];
    if (index < 0 || index >= PC_ITEM_HELP_COUNT)
        return "";
    if (!help[index][0])
        pc_ui_text_decode((const unsigned char*)pc_item_help_text(index), PC_ITEM_HELP_BYTES,
            help[index], sizeof help[index]);
    return help[index];
}

const unsigned char* pc_ui_item_name_bytes(int id)
{
    return id >= 0 && id < PC_ITEM_NAME_COUNT ? (const unsigned char*)pc_item_name_text(id) : NULL;
}

int pc_ui_disc_read(const char* path, unsigned char** out, unsigned* size) { return read_file(path, out, size); }

int pc_ui_disc_read_record(const unsigned char* record, unsigned bytes, unsigned char** out)
{
    unsigned lba = record[0] | record[1] << 8 | record[2] << 16 | (unsigned)record[3] << 24;
    unsigned char* data;
    if (!bytes || !pc_asset_source_present() || !(data = malloc(bytes)))
        return 0;
    int sector, asset = pc_asset_at((int)lba, &sector);
    if (asset < 0 || !pc_asset_read(asset, sector, bytes, data)) {
        free(data);
        return 0;
    }
    *out = data;
    return 1;
}
