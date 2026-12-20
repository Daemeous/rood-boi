#ifndef PC_WORKSHOP_CATALOG_H
#define PC_WORKSHOP_CATALOG_H


#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PC_WORKSHOP_BLADE,
    PC_WORKSHOP_SHIELD,
    PC_WORKSHOP_ARMOR,
    PC_WORKSHOP_KIND_COUNT
} pc_workshop_kind;

typedef struct {
    unsigned model, category, damage_type, cost_type, cost, gem_slots;
    unsigned strength, intelligence, agility;
    unsigned range, range_near, range_far, attack_shape;
} pc_workshop_result;

/* The matrix slots follow the ordered operands in each workshop formula. */
int pc_workshop_recipe(pc_workshop_kind kind, int pair, int materials,
    int* result_id, int* material, const pc_workshop_result** result);
const pc_workshop_result* pc_workshop_template(pc_workshop_kind kind, unsigned id);
/* The workshop's tables alone, once (the game loads them with the status catalog; rood-studio names its weapons by them). */
void pc_workshop_catalog_load(void);

int pc_workshop_combine(pc_workshop_kind kind, void* first, void* second, void* result);

#ifdef __cplusplus
}
struct lua_State;
void pc_workshop_catalog_push_lua(lua_State* L);
#endif
#endif
