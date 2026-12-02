/* "By name": the sort the game's item lists lack (the originals sort by a stat
 * only). Pure C, no game types: the bag's (items_bridge.c, MENU3 / MENUB's
 * classic sort list) and the container's (container_ops.c, MENUD's) lists
 * call it with a callback that gives a record's name as the list draws it.
 *
 * The key is the name, UTF-8, case-insensitive; the sort is stable, so equal
 * names keep their previous order; ascending only. A sort permutes a
 * display-order list: the records never move. Any number of entries (the work
 * arrays are allocated for n). */
#ifndef ROOD_UI_NAME_SORT_H
#define ROOD_UI_NAME_SORT_H

#ifdef __cplusplus
extern "C" {
#endif

/* The stat id of the By name row in every category's sort list (past
 * ITEMHELP's sort stats, which end at 56: PC_UI_STAT_NAMES). */
#define PC_SORT_NAME 57

/* The row's label and description (UTF-8, PC-authored: the disc has no text for it). */
const char* pc_sort_name_label(void);
const char* pc_sort_name_help(void);
/* The classic lists' labels, in the game's own all-capitals style: the By name row's (NAME), and the one the game's SORT criterion
 * (ITEMHELP stat 0, whose help text says "Sorts items by category.") is shown under (CATEGORY; the game's data and the SORT
 * command's name are untouched). The modern menus keep their own casing (pc_sort_name_label). */
const char* pc_sort_name_label_classic(void);
const char* pc_sort_category_label_classic(void);
/* The classic list's label of the game's stat `stat` (a sort criterion's ITEMHELP stat id) in the game's text encoding: *label is
 * set for the stat that is shown under another name (the SORT criterion), else left. */
void pc_sort_stat_text(int stat, char** label);
/* The same in the game's text encoding for the classic sort list (items_bridge.c;
 * static buffers, valid until exit, aligned for the game's copies). */
void pc_sort_name_text(char** label, char** help);

/* `key` writes the UTF-8 name of entry `id` (a list entry: the record's
 * 1-based slot) into out[cap]. */
typedef void (*pc_name_key_fn)(void* user, int id, char* out, int cap);

/* Sorts the nonzero entries of a list of `cap` entries, in place: the sorted
 * ones first in order, the rest zero (the list is a packed front, as the game's
 * are). Returns 1; 0 (the list untouched) when memory is short. */
int pc_name_sort_u8(unsigned char* list, int cap, pc_name_key_fn key, void* user);
int pc_name_sort_u16(unsigned short* list, int cap, pc_name_key_fn key, void* user);
/* The core: ids[0..n) reordered (every entry kept). */
int pc_name_sort(int* ids, int n, pc_name_key_fn key, void* user);

#ifdef __cplusplus
}
#endif
#endif
