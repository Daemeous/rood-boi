#ifndef ROOD_ITEM_CATALOG_H
#define ROOD_ITEM_CATALOG_H

enum { PC_ITEM_NAME_COUNT = 512, PC_ITEM_NAME_BYTES = 24, PC_ITEM_HELP_COUNT = 679, PC_ITEM_HELP_BYTES = 96 };

#ifdef __cplusplus
extern "C" {
#endif

/* Encoded strings for the classic menus. Treat the returned storage as read-only. */
char* pc_item_name_text(int id);
char* pc_item_help_text(int index);
unsigned pc_item_category_end(unsigned category);
void pc_item_catalog_load(void);

#ifdef __cplusplus
}
void pc_item_catalog_push_lua(struct lua_State* L, const char* group);
#endif

#endif
