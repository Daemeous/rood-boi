#ifndef DATA_ROOT_H
#define DATA_ROOT_H
/* The folder whose data/ holds the disc's unpacked files (setup_disc.c writes them, asset_catalog.c reads them):
 *   1. $ROOD_DATA_ROOT;
 *   2. with $ROOD_ASSETS set, the working directory (a developer's tree, marked or not);
 *   3. the first of these with a whole tree of this build (data/.unpacked): the game's folder (the working directory when the game's own
 *      files, pc/assets, are there; else the executable's), the executable's folder, the user's (content_root.h user_dir);
 *   4. without one, where a tree goes: the game's folder when files can be made in it, else the user's. */
#ifdef __cplusplus
extern "C" {
#endif
const char* pc_data_root(void); /* UTF-8; valid until pc_data_root_reset */
int pc_asset_tree_verified(void); /* a whole tree is there; asks nothing of the disk but the marker, and makes nothing */
void pc_data_root_reset(void);
int pc_folder_writable(const char* utf8); /* asked by making a file there and removing it */
#ifdef __cplusplus
}
#endif
#endif
