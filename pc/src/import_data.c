/* The data imports' starting values, read from the disc at start-up (import_data.h). */
#include "import_data.h"
#include "asset_catalog.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void pc_import_data_load(void)
{
    const char* loaded = NULL;
    unsigned char* file = NULL;
    unsigned size = 0;
    unsigned long long total = 0;
    for (int i = 0; i < pc_import_region_count; i++) {
        const struct pc_import_region* r = &pc_import_regions[i];
        if (!loaded || strcmp(loaded, r->path)) {
            free(file);
            loaded = r->path;
            file = pc_asset_load(r->path, &size);
            if (!file) {
                fprintf(stderr, "rood: the disc has no %s, which the game's starting data is read from\n", r->path);
                exit(1);
            }
        }
        if (r->offset + r->bytes > size) {
            fprintf(stderr, "rood: %s is %u bytes, the game's data reads up to byte %u of it: this is not the disc the game was written for\n", r->path, size,
                r->offset + r->bytes);
            exit(1);
        }
        if (r->kind) {
            uint64_t* out = r->region;
            for (unsigned w = 0; w < r->bytes / 4; w++) {
                uint32_t word;
                memcpy(&word, file + r->offset + w * 4, 4);
                out[w] = word;
            }
            for (int k = 0; k < r->reloc_count; k++)
                memcpy((unsigned char*)r->region + r->relocs[k].offset, &r->relocs[k].value, 8);
        } else {
            memcpy((unsigned char*)r->region + r->pad, file + r->offset, r->bytes);
        }
        total += r->bytes;
    }
    free(file);
    fprintf(stderr, "[import] %d data regions, %llu bytes read from the disc\n", pc_import_region_count, total);
}
