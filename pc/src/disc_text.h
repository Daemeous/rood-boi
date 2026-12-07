#ifndef DISC_TEXT_H
#define DISC_TEXT_H
/* A table of the game's own text (the menus' string tables, VS_<table>_OFFSET in build/assets/<stem>.h) is read from the disc at start-up, not built into the program:
 * the C unit defines its array with the right size (the build's generated <stem>.vsString holds only a word count) and names it here; import_data.c fills it from the
 * file and place pc/names/string_assets.tsv gives for the key (<stem>) before the overlays take their initial statics. */
void pc_disc_text_register(void* array, unsigned bytes, const char* key);
#define PC_DISC_TEXT(array, key) \
    __attribute__((constructor)) static void pc_disc_text_##array(void) { pc_disc_text_register(array, sizeof array, key); }
#endif
