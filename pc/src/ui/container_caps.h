/* The storage container's capacity: the one place that says how many items of
 * each category it holds (it was three tables: MENUD, MENU7 and
 * ui/container_ops.c). Pure C, no game types, so the probe links it.
 *
 * The setting container_capacity (project_settings.cpp, the dev tools'
 * Gameplay panel, the settings RPC) is the limit per category, 1..999.
 * Category 7 (the "Manage" entry) has 2 slots, always. Lowering the setting
 * limits what can be added, never what a container already holds: every loop
 * over the records runs over the slots (pc_ctr_slots), which are the working
 * container's fixed extent (vs_menu_containerData, 999 per category). */
#ifndef ROOD_UI_CONTAINER_CAPS_H
#define ROOD_UI_CONTAINER_CAPS_H

#ifdef __cplusplus
extern "C" {
#endif

enum { PC_CTR_CAP_MAX = 999, PC_CTR_CAP_DEFAULT = 999 };

/* the setting container_capacity (read through pc_ctr_cap_setting, which clamps) */
extern int pc_container_capacity;
int pc_ctr_cap_setting(void);

/* how many records the working container holds of a category (its arrays' extent: what every loop over the
 * records and every index offset uses, so lowering the setting below what a container holds never hides an item) */
int pc_ctr_slots(int category);

/* the limit for adding to a container: the setting (7, the Manage entry: 2) */
int pc_ctr_cap(int category);

#ifdef __cplusplus
}
#endif
#endif
