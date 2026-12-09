#ifndef ROOD_STATUS_CATALOG_H
#define ROOD_STATUS_CATALOG_H

#ifdef __cplusplus
extern "C" {
#endif

/* Shared update counts for actor timers and AI planning. See status_timings.zig. */
typedef struct {
    unsigned char attribute_modifiers;
    unsigned char movement_modifiers;
    unsigned char equipment_and_elements;
    unsigned char paralysis_and_numbness;
    unsigned char poison_pulse;
    unsigned char regeneration_pulse;
} pc_status_timings;

typedef struct {
    unsigned int subject_mask;
    unsigned int replacement_mask;
    unsigned int blocking_mask;
} pc_status_rule;

typedef struct {
    pc_status_rule status[32];
    unsigned int limb_injury_status[4];
    unsigned int limb_expiry_mask[4];
} pc_status_rules;

const pc_status_rules* pc_status_catalog_rules(void);
unsigned short pc_break_art_threshold(unsigned category, unsigned art);
unsigned short pc_battle_ability_threshold(unsigned ability);
void pc_status_catalog_load(void);
const pc_status_timings* pc_status_catalog_timings(void);

#ifdef __cplusplus
}
void pc_break_art_learning_push_lua(struct lua_State* L);
void pc_battle_ability_learning_push_lua(struct lua_State* L);
void pc_status_rules_push_lua(struct lua_State* L);
void pc_status_catalog_push_lua(struct lua_State* L);
#endif
#endif
