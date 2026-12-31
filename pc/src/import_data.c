/* The data imports' starting values, read from the disc at start-up (import_data.h). */
#include "import_data.h"
#include "status_catalog.h"
#include "event_import.h"
#include "event_scripts.h"
#include "asset_catalog.h"
#include "disc_text.h"
#include "lua/sha256.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Only file sizes and digests are compiled in. Check every input behind the
 * committed import analysis before writing any of the game's initial data. */
static const struct { const char* path; unsigned size; const char* sha256; } import_files[] = {
#include "import_file_identities.inc"
};

const char* pc_import_file_path(int i)
{
    return i >= 0 && i < (int)(sizeof import_files / sizeof *import_files) ? import_files[i].path : NULL;
}

static unsigned char* read_verified_file(size_t index, unsigned* size)
{
    const char* path = import_files[index].path;
    unsigned char* file = pc_asset_load(path, size);
    if (!file) {
        fprintf(stderr, "rood: the disc is missing %s\n", path);
        exit(1);
    }
    if (*size != import_files[index].size || !pc_sha256_matches(file, *size, import_files[index].sha256)) {
        fprintf(stderr, "rood: %s differs from the disc the game was written for\n", path);
        exit(1);
    }
    return file;
}

unsigned char* pc_import_verified_file(const char* path, unsigned* size)
{
    for (size_t i = 0; i < sizeof import_files / sizeof *import_files; ++i)
        if (!strcmp(path, import_files[i].path))
            return read_verified_file(i, size);
    fprintf(stderr, "rood: no verified disc identity for %s\n", path);
    exit(1);
}

static void check_import_files(void)
{
    for (size_t i = 0; i < sizeof import_files / sizeof *import_files; ++i) {
        unsigned size;
        free(read_verified_file(i, &size));
    }
}

/* The text arrays the C units named (disc_text.h), in constructor order. */
static struct { void* array; unsigned bytes; const char* key; } texts[256];
static int text_count;

/* The original copied 24 bytes into the actor name, including four bytes
 * following its label. Keep that exact source independent of art learning. */
unsigned char pc_placeholder_actor_name[24] __attribute__((section(".data.rood_host")));
PC_DISC_TEXT(pc_placeholder_actor_name, "SLUS_010.40/placeholderActorName");

void pc_disc_text_register(void* array, unsigned bytes, const char* key)
{
    if (text_count == (int)(sizeof texts / sizeof *texts)) {
        fprintf(stderr, "rood: more text tables than import_data.c holds\n");
        exit(1);
    }
    texts[text_count].array = array, texts[text_count].bytes = bytes, texts[text_count].key = key, ++text_count;
}

void pc_import_data_load(void)
{
    check_import_files();
    pc_status_catalog_load();
    pc_events_import_startup(); /* every event script as a document in the content tree (E1) */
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
    pc_events_install_subroutine(1); /* over the region's disc bytes: BATTLE.PRG's subroutine runs from its document (E2) */
    for (int t = 0; t < text_count; t++) {
        const struct pc_text_source* src = NULL;
        for (int i = 0; i < pc_text_source_count && !src; i++)
            if (!strcmp(pc_text_sources[i].key, texts[t].key))
                src = &pc_text_sources[i];
        if (!src || src->bytes != texts[t].bytes) {
            fprintf(stderr, "rood: text table %s: the build and the program disagree about it (%u bytes)\n", texts[t].key, texts[t].bytes);
            exit(1);
        }
        if (!loaded || strcmp(loaded, src->path)) {
            free(file);
            loaded = src->path;
            file = pc_asset_load(src->path, &size);
            if (!file) {
                fprintf(stderr, "rood: the disc has no %s, which the game's text is read from\n", src->path);
                exit(1);
            }
        }
        if (src->offset + src->bytes > size) {
            fprintf(stderr, "rood: %s is %u bytes, the game's text reads up to byte %u of it: this is not the disc the game was written for\n", src->path, size,
                src->offset + src->bytes);
            exit(1);
        }
        memcpy(texts[t].array, file + src->offset, src->bytes);
        total += src->bytes;
    }
    free(file);
    fprintf(stderr, "[import] %d data regions and %d text tables, %llu bytes read from the disc\n", pc_import_region_count, text_count, total);
}
