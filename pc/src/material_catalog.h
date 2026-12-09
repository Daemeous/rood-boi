#ifndef ROOD_MATERIAL_CATALOG_H
#define ROOD_MATERIAL_CATALOG_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int strength;
    int intelligence;
    int agility;
} pc_material_modifiers;

/* Inventory material IDs and the workshop ID from the room environment. */
pc_material_modifiers pc_material_stats(unsigned material);
unsigned pc_workshop_material_mask(unsigned workshop);

#ifdef __cplusplus
}
void pc_material_catalog_push_lua(struct lua_State* L);
#endif

#endif
