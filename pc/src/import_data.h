#ifndef IMPORT_DATA_H
#define IMPORT_DATA_H
/* The data imports' starting values (the original's tables, strings and initial statics that C code reads by name) are read from the disc at
 * start-up (import_data.c), not built into the program: build_boot.py generates native_imports.c with every region zero and this manifest. */

struct pc_import_reloc {
    unsigned offset;               /* byte offset in the region */
    unsigned long long value;      /* the address of the moved import the word pointed at on the PS1 */
};

struct pc_import_region {
    void* region;                  /* the zero-initialised array */
    unsigned size;                 /* its bytes */
    int kind;                      /* 0: bytes (pad zero bytes, then the file's); 1: 32-bit words widened to 64 bits */
    const char* path;              /* the disc file the bytes come from */
    unsigned offset;               /* where in the file */
    unsigned bytes;                /* how many bytes of the file */
    unsigned pad;
    const struct pc_import_reloc* relocs;
    int reloc_count;
};

extern const struct pc_import_region pc_import_regions[];
extern const int pc_import_region_count;

struct pc_text_source {
    const char* key;               /* the table's name: its stem under build/assets (disc_text.h) */
    const char* path;              /* the disc file */
    unsigned offset, bytes;        /* where in it, how long */
};
extern const struct pc_text_source pc_text_sources[];
extern const int pc_text_source_count;

/* Fill every region from the disc, before the overlay modules take their initial statics. A file the disc lacks, or one too short for what the
 * game's code reads from it, stops the game naming the file. */
void pc_import_data_load(void);
/* Read a manifest-verified source into a malloc-owned buffer. */
unsigned char* pc_import_verified_file(const char* path, unsigned* size);
/* The files the game checks at start-up, by index (NULL past the last). */
const char* pc_import_file_path(int i);
#endif
