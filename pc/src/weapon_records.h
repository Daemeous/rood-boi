/* The weapon model records by index, null past the table (game/battle/weapon_records.zig: two for each of actors 0-9). Wherever
 * vs_battle_wepModels is declared. */
#ifndef PC_WEAPON_RECORDS_H
#define PC_WEAPON_RECORDS_H
#define PC_WEAPON_RECORDS 20
#define PC_WEAPON_RECORD(k) ((unsigned long)(k) < PC_WEAPON_RECORDS ? vs_battle_wepModels[(k)] : NULL)
#endif
