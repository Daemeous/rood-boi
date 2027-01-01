/* Training spawns: any bestiary enemy spawned into the room the player is in, whatever its zone
 * (pc/docs/plans/2026-12-14-enemy-spawn.md). The groundwork of a training room; RPC spawn_enemy drives it.
 *
 * The table: a bestiary entry (MENU9's MON.BIN, 44 bytes each) names a ZUD by its index in MENU9's ZUD list
 * (vs_menu9_zudAsset). A ZUD MAP/ZxxxUyy.ZUD is the zone file ZONExxx.ZND's ZUD yy: that zone's enemy part lists it
 * as its CD file yy, beside enemy record yy (0x464 bytes, vs_battle_charInitData), whose mpdIdentifer is yy. The
 * spawn settings (the 8 setting bytes, the facing rule, the pose) come from the first of the zone's room spawns
 * (MPD enemy sections, 0x28 bytes each) that names record yy. Read from the disc once, on first use: nothing of the
 * disc is kept in the repository.
 *
 * The spawn: the game's own steps (vs_actors_spawnRoomEnemy.zig pc_enemy_spawn_queue / pc_enemy_spawn_install: the
 * actor's block, its models queued from the ZUD, the object-data queue run, the actor installed and its AI made) with
 * the record and the ZUD this unit holds in host memory, never the zone's (its ZUD cache and its records stay the
 * room's own). Started from the free field (battle_exec.zig: pc_enemy_spawn_poll, beside the dev RPC action), the
 * queue run a few entries a frame until it is empty.
 *
 * The mark: the actor's roomSpawnIndex is 0x60 + its slot (0x70 + its slot when passive; trainingIndex): its defeat
 * counts no kill, sets no kill flag and drops nothing (enemy_defeated.zig), it is never remembered with the room
 * (vs_actors_rememberEnemy.zig), and killCounted is set so its killing blow counts no weapon kill. Passive: its
 * commandState held at 0x40 (the game's "held after a cutscene": the AI's frame skips it) each free-field frame, so it
 * stands and takes blows but neither moves nor attacks. */
#include <string.h>
#include "common.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/30DB0.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/3A1A0.h"
#include "../../pc/src/game/SLUS_010.40/main.h"
#include "asset_catalog.h"
#include "snapshot.h"

extern int snprintf(char*, unsigned long, const char*, ...);
extern int sscanf(const char*, const char*, ...);
extern void* memcpy(void*, const void*, unsigned long);
extern void* memset(void*, int, unsigned long);
extern void free(void*);
extern double atan2(double, double);
extern double cos(double), sin(double);

int vs_menu9_zudAsset(int id); /* MENU9 592C.c: the ZUD a bestiary entry's zudId names (-1: outside the list) */
int vs_menu9_zudCount(void);
extern int pc_ui_text_decode(const unsigned char* text, int max_bytes, char* out, int out_size) __attribute__((weak));
/* vs_actors_spawnRoomEnemy.zig */
extern vs_battle_actor* pc_enemy_spawn_queue(int id, vs_battle_charInitData* data, void* file, void* spawn, int flags);
extern int pc_enemy_spawn_install(int id, vs_battle_charInitData* data, void* spawn, int flags, vs_battle_actor* actor, int passive);
extern u_char vs_actors_usesSecondaryBodyModel[];
extern int vs_battle_getEmptyObjectDataSlot(void); /* 30DB0.c */
extern int vs_battle_processObjectDataQueue(void);

#define BODY(a) ((vs_actors_ModelInstance*)((char*)(a) + __builtin_offsetof(D_800F4538_t, instance)))

enum { ENTRIES = 78, MON_BYTES = 44, RECORD = 0x464, SPAWN = 0x28 };

typedef struct {
    int ok;
    char name[32];
    char zud[24];         /* MAP/ZxxxUyy.ZUD */
    int zone, record;     /* ZONExxx.ZND's record yy */
    int kind, two_part;   /* characterKind; usesSecondaryBodyModel */
    int hp;
    int spawns;           /* the zone's room spawns of the record */
    int kill_flags[2];    /* MON.BIN: the first kill flag that unlocks the entry and their count */
    char why[80];         /* not ok: why */
    unsigned char settings[8], facing_rule, pose, variant; /* the first room spawn's */
    unsigned char data[RECORD];
} entry_t;

static entry_t table[ENTRIES + 1]; /* (the last: a zone's record asked for by number, pc_enemy_spawn_zone_entry) */
static int table_built, table_ok;

static unsigned u32(const unsigned char* p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24; }

static void read_record(entry_t* t, int asset, const char* path, int zone, int record);
/* ZONExxx.ZND's enemy part: N, N CD files (sector, bytes), N records. */
static void read_entry(int e, const unsigned char* mon, unsigned mon_size, entry_t* t)
{
    memset(t, 0, sizeof *t);
    t->zone = t->record = -1;
    if ((unsigned)(e + 1) * MON_BYTES > mon_size) {
        snprintf(t->why, sizeof t->why, "past MON.BIN's end");
        return;
    }
    const unsigned char* m = mon + e * MON_BYTES;
    if (pc_ui_text_decode)
        pc_ui_text_decode(m + 18, 26, t->name, sizeof t->name);
    int zud_id = (short)(m[0] | m[1] << 8);
    t->kill_flags[0] = (short)(m[4] | m[5] << 8), t->kill_flags[1] = (short)(m[6] | m[7] << 8);
    int asset = zud_id >= 0 && zud_id < vs_menu9_zudCount() ? vs_menu9_zudAsset(zud_id) : -1;
    const char* path = asset >= 0 ? pc_asset_path(asset) : NULL;
    int zone, record;
    if (!path || sscanf(path, "MAP/Z%3dU%2d.ZUD", &zone, &record) != 2) {
        snprintf(t->why, sizeof t->why, "zudId %d names no zone ZUD (%s)", zud_id, path ? path : "none");
        return;
    }
    read_record(t, asset, path, zone, record);
}
/* (entry `t` from ZONE<zone>.ZND's enemy record `record`, whose ZUD is asset `asset` at `path`) */
static void read_record(entry_t* t, int asset, const char* path, int zone, int record)
{
    snprintf(t->zud, sizeof t->zud, "%s", path);
    t->zone = zone, t->record = record;
    char znd_path[32];
    snprintf(znd_path, sizeof znd_path, "MAP/ZONE%03d.ZND", zone);
    unsigned size = 0;
    unsigned char* znd = pc_asset_load(znd_path, &size);
    if (!znd || size < 0x1C) {
        snprintf(t->why, sizeof t->why, "%s is not on the disc", znd_path);
        free(znd);
        return;
    }
    unsigned part = u32(znd + 8), n = part + 4 <= size ? u32(znd + part) : 0;
    unsigned records = part + 4 + 8 * n, at = records + RECORD * (unsigned)record;
    if (n == 0 || (unsigned)record >= n || at + RECORD > size) {
        snprintf(t->why, sizeof t->why, "%s has %u enemy records, not %d", znd_path, n, record + 1);
        free(znd);
        return;
    }
    const unsigned char* file = znd + part + 4 + 8 * record;
    if ((int)u32(file) != pc_asset_first_sector(asset) || (int)u32(znd + at + RECORD - 4) != record) {
        snprintf(t->why, sizeof t->why, "%s record %d is not %s's (sector %u, id %u)", znd_path, record, path, u32(file),
            u32(znd + at + RECORD - 4));
        free(znd);
        return;
    }
    memcpy(t->data, znd + at, RECORD);
    const vs_battle_charInitData* d = (const vs_battle_charInitData*)t->data;
    t->kind = (u_char)d->characterKind;
    t->two_part = vs_actors_usesSecondaryBodyModel[t->kind] != 0;
    t->hp = d->hp;
    /* the zone's rooms (its MPD files): the first spawn of this record gives the settings */
    unsigned mpd = u32(znd), mpd_len = u32(znd + 4);
    for (unsigned k = 0; k + 1 <= mpd_len / 8 && mpd + 8 * k + 8 <= size; k++) {
        int sector;
        int room_asset = pc_asset_at((int)u32(znd + mpd + 8 * k), &sector);
        if (room_asset < 0 || sector != 0)
            continue;
        unsigned room_size = 0;
        unsigned char* room = pc_asset_load(pc_asset_path(room_asset), &room_size);
        if (room && room_size >= 48) {
            unsigned off = u32(room + 32), len = u32(room + 36);
            for (unsigned s = 0; s < len / SPAWN && off + (s + 1) * SPAWN <= room_size; s++) {
                const unsigned char* sp = room + off + s * SPAWN;
                if (sp[0] != 0 || sp[4] != record)
                    continue;
                if (!t->spawns++) {
                    memcpy(t->settings, sp + 16, 8);
                    t->facing_rule = sp[0x23], t->variant = sp[0x25], t->pose = sp[0x26];
                }
            }
        }
        free(room);
    }
    free(znd);
    t->settings[0] &= 0xF0; /* flags30's link group: the home room's, not a training spawn's */
    t->ok = 1;
}

static void build_table(void)
{
    if (table_built)
        return;
    table_built = 1;
    unsigned size = 0;
    unsigned char* mon = pc_asset_load("SMALL/MON.BIN", &size);
    table_ok = 0;
    for (int e = 0; e < ENTRIES; e++) {
        if (!mon) {
            memset(&table[e], 0, sizeof table[e]);
            snprintf(table[e].why, sizeof table[e].why, "SMALL/MON.BIN is not on the disc");
            continue;
        }
        read_entry(e, mon, size, &table[e]);
        table_ok += table[e].ok;
    }
    free(mon);
}

/* A zone's enemy record by number (a boss or a part no bestiary entry names: a test's), as the spawn's entry ENTRIES; -1 and `why` when it
 * does not resolve. */
int pc_enemy_spawn_zone_entry(int zone, int record, char* why, int size)
{
    char path[32];
    snprintf(path, sizeof path, "MAP/Z%03dU%02d.ZUD", zone, record);
    int asset = pc_asset_find(path);
    entry_t* t = &table[ENTRIES];
    memset(t, 0, sizeof *t);
    if (asset < 0)
        return snprintf(why, size, "%s is not on the disc", path), -1;
    read_record(t, asset, path, zone, record);
    snprintf(t->name, sizeof t->name, "%s", path);
    if (!t->ok)
        return snprintf(why, size, "%s", t->why), -1;
    return ENTRIES;
}

/* ---- the spawn ---- */
enum { IDLE, QUEUE, DRAIN };
static struct {
    int phase, slot, entry, passive, flags;
    int place[2], has_place; /* world x, z: the exact place (else the cell's middle) */
    int facing;              /* 12-bit; -1: toward Ashley */
    unsigned char* zud;
    vs_battle_actor* actor;
    vs_battle_charInitData data;
    union {
        unsigned char bytes[SPAWN];
        int align;
    } spawn;
    int last_slot;
    char message[120];
    /* RPC {action: "remove"}: the slot and the actor it held when asked (game state with the rest of the job: a rewind or a
     * load takes it back with the actors) */
    int remove_slot;
    vs_battle_actor* remove_actor;
    D_800F4538_t* remove_record;
} job = { .last_slot = -1 };
/* (the ZUD in the game's heap, which the object-data queue reads from while the job drains, and the actors: places in a
   save state) */
PC_SNAPSHOT_POINTERS(job.zud, 1);
PC_SNAPSHOT_POINTERS(job.actor, 1);
PC_SNAPSHOT_POINTERS(job.remove_actor, 1);
PC_SNAPSHOT_POINTERS(job.remove_record, 1);

static D_800F4538_t* record_at(int slot) { return slot >= 0 && slot < 17 ? vs_actors_actorRecords[slot] : NULL; }
static int slot_free(int slot) { return slot > 0 && slot < 16 && !vs_battle_actors[slot] && !record_at(slot); }

static void finish(const char* message)
{
    if (job.zud)
        vs_main_freeHeapR(job.zud);
    job.zud = NULL;
    job.phase = IDLE;
    snprintf(job.message, sizeof job.message, "%s", message);
}

/* A passive training spawn's hold, each free-field frame: the AI's frame skips commandState 0x40, and whatever the AI or
 * a hit's settling left there (0, 0x80 deciding, 8 an attack let go) goes back to it; 0x20 (down) and 0x10 (a cutscene's)
 * stay theirs. */
static void hold_passive(void)
{
    for (int i = 1; i < 16; i++) {
        vs_battle_actor* a = vs_battle_actors[i];
        if (a && (a->roomSpawnIndex & 0xF0) == 0x70 && a->commandState != 0x20 && a->commandState != 0x10)
            a->commandState = 0x40;
    }
}

/* RPC spawn_enemy {action: "remove", slot}: the actor in the slot removed the game's way (vs_actors_removeActorAtSlot: its models
 * released, as a script's removal or a defeat does) at the next free-field frame, if the slot still holds that actor then.
 * Tests: the texture slots' sharing. */
extern void vs_actors_removeActorAtSlot(int slot);
int pc_enemy_spawn_remove(int slot, char* why, int size)
{
    if (slot < 1 || slot >= 16 || !vs_battle_actors[slot])
        return snprintf(why, size, "no actor in slot %d", slot), 0;
    if (job.remove_slot)
        return snprintf(why, size, "a removal is under way"), 0;
    job.remove_slot = slot, job.remove_actor = vs_battle_actors[slot], job.remove_record = record_at(slot);
    return slot;
}

/* battle_exec.zig, field mode 1 (the free field), each frame. */
int pc_enemy_spawn_poll(void)
{
    if (job.remove_slot) {
        int slot = job.remove_slot;
        if (vs_battle_actors[slot] == job.remove_actor && record_at(slot) == job.remove_record) {
            vs_actors_removeActorAtSlot(slot);
            snprintf(job.message, sizeof job.message, "removed slot %d", slot);
        } else
            snprintf(job.message, sizeof job.message, "slot %d no longer holds the actor asked for: nothing removed", slot);
        job.remove_slot = 0, job.remove_actor = NULL, job.remove_record = NULL;
    }
    hold_passive();
    if (job.phase == QUEUE) {
        if (!slot_free(job.slot) || (table[job.entry].two_part && !slot_free(job.slot + 4))) {
            finish("the slot was taken before the spawn began");
            return 0;
        }
        job.actor = pc_enemy_spawn_queue(job.slot, &job.data, job.zud, job.spawn.bytes, job.flags);
        if (!job.actor) {
            finish("the game refused the slot");
            return 0;
        }
        job.phase = DRAIN;
    }
    if (job.phase == DRAIN) {
        for (int k = 0; k < 16 && vs_battle_getEmptyObjectDataSlot() != 0; k++)
            vs_battle_processObjectDataQueue();
        if (vs_battle_getEmptyObjectDataSlot() != 0)
            return 0;
        if (!pc_enemy_spawn_install(job.slot, &job.data, job.spawn.bytes, job.flags, job.actor, job.passive)) {
            finish("its models did not load: nothing spawned");
            return 0;
        }
        D_800F4538_t* r = record_at(job.slot);
        D_800F4538_t* ashley = record_at(0);
        if (r && job.has_place) {
            BODY(r)->position.vx = (short)job.place[0];
            BODY(r)->position.vz = (short)job.place[1];
        }
        if (r && ashley) {
            int facing = job.facing;
            if (facing < 0) { /* toward Ashley: facing = 0xC00 - atan2(dz, dx) in 12-bit turns */
                double dx = BODY(ashley)->position.vx - BODY(r)->position.vx, dz = BODY(ashley)->position.vz - BODY(r)->position.vz;
                facing = (int)(0xC00 - atan2(dz, dx) * 4096.0 / (2 * 3.14159265358979));
            }
            BODY(r)->facing = (short)(facing & 0xFFF);
        }
        job.last_slot = job.slot;
        char text[120];
        snprintf(text, sizeof text, "spawned %s in slot %d", table[job.entry].name, job.slot);
        finish(text);
    }
    return 0;
}

/* A test's forced failures of actor texture loads, as a file that does not decode would fail (parse_shp.zig loadTexture), host
 * state: RPC spawn_enemy {fail_texture: true} fails the next load (taken by it); RPC fail_actor_textures {who} fails every load
 * until set back: "others" every record's but Ashley's (a room's enemies, a scene's actors), "ashley" his (record 0), "none";
 * ROOD_TEST_FAIL_ACTOR_TEXTURES, the same from the start. */
static int texture_fail __attribute__((section(".data.rood_host")));
static int texture_fail_who __attribute__((section(".data.rood_host"))); /* 1 Ashley's, 2 the others' */
void pc_enemy_spawn_fail_texture(void) { texture_fail = 1; }
void pc_actor_textures_fail(int who) { texture_fail_who = who; }
int pc_actor_texture_fails(int record)
{
    extern char* getenv(const char*); /* (the host's: the game's stdlib.h has none) */
    static int read __attribute__((section(".data.rood_host")));
    if (!read) { /* ROOD_TEST_FAIL_ACTOR_TEXTURES=ashley|others: the same from the start (a test's: Ashley's first load) */
        const char* who = getenv("ROOD_TEST_FAIL_ACTOR_TEXTURES");
        read = 1;
        if (who)
            texture_fail_who = !strcmp(who, "ashley") ? 1 : !strcmp(who, "others") ? 2 : 0;
    }
    int fail = texture_fail || (texture_fail_who & (record == 0 ? 1 : 2));
    texture_fail = 0;
    return fail;
}

/* ---- RPC spawn_enemy (dev_rpc.c) ---- */
static int json_text(char* out, int size, const char* s)
{
    int n = snprintf(out, size, "\"");
    for (; *s && n < size - 3; s++)
        out[n++] = *s == '"' || *s == '\\' ? '\'' : *s;
    return n + snprintf(out + n, size - n, "\"");
}

/* The table, the job's state. */
int pc_enemy_spawn_json(int with_table, char* out, int size)
{
    build_table();
    int n = snprintf(out, size, "{\"entries\":%d,\"resolved\":%d,\"phase\":%d,\"slot\":%d,\"message\":", ENTRIES, table_ok,
        job.phase, job.last_slot);
    n += json_text(out + n, size - n, job.message);
    if (with_table) {
        n += snprintf(out + n, size - n, ",\"table\":[");
        for (int e = 0; e < ENTRIES && n < size - 400; e++) {
            const entry_t* t = &table[e];
            const vs_battle_charInitData* d = (const vs_battle_charInitData*)t->data;
            n += snprintf(out + n, size - n, "%s{\"entry\":%d,\"ok\":%s,\"name\":", e ? "," : "", e, t->ok ? "true" : "false");
            n += json_text(out + n, size - n, t->name);
            n += snprintf(out + n, size - n, ",\"zud\":\"%s\",\"zone\":%d,\"record\":%d,\"kind\":%d,\"two_part\":%d,\"spawns\":%d,\"kill_flags\":[%d,%d]",
                t->zud, t->zone, t->record, t->kind, t->two_part, t->spawns, t->kill_flags[0], t->kill_flags[1]);
            if (t->ok)
                n += snprintf(out + n, size - n,
                    ",\"armed\":%s,\"subtype\":%d,\"hp\":%d,\"mp\":%d,\"str\":%d,\"int\":%d,\"agl\":%d,\"class\":%d,\"limb_hp\":[%d,%d,%d,%d,%d,%d]",
                    d->weapon.blade.wepId || d->shield.base.wepId ? "true" : "false", d->subType, d->hp, d->mp, d->strength, d->intelligence, d->agility, d->enemyClass, d->limbs[0].hp,
                    d->limbs[1].hp, d->limbs[2].hp, d->limbs[3].hp, d->limbs[4].hp, d->limbs[5].hp);
            else {
                n += snprintf(out + n, size - n, ",\"why\":");
                n += json_text(out + n, size - n, t->why);
            }
            n += snprintf(out + n, size - n, "}");
        }
        n += snprintf(out + n, size - n, "]");
    }
    n += snprintf(out + n, size - n, "}");
    return n < size ? n : -1;
}

/* Starts a spawn of bestiary entry `entry` (0-77): at tile cell[0], cell[1] (cell[0] < 0: none), or world place[0], place[1]
 * (has_place), else two tiles in front of Ashley; facing a 12-bit angle (-1: toward Ashley); slot 0 picks the first free
 * of 2-9 (a two-part enemy also takes slot + 4). 0 and `why` when it cannot start. */
int pc_enemy_spawn_request(int entry, const int cell[2], const int place[2], int has_place, int facing, int passive, int slot,
    char* why, int size)
{
    build_table();
    if (entry < 0 || entry > ENTRIES)
        return snprintf(why, size, "entry %d is not a bestiary entry (0-%d)", entry, ENTRIES - 1), 0;
    if (!table[entry].ok)
        return snprintf(why, size, "entry %d does not resolve: %s", entry, table[entry].why), 0;
    if (job.phase != IDLE)
        return snprintf(why, size, "a spawn is under way"), 0;
    D_800F4538_t* ashley = record_at(0);
    if (!vs_battle_actors[0] || !ashley || _zoneContext.tileColumns <= 0)
        return snprintf(why, size, "no room with Ashley in it"), 0;
    int two = table[entry].two_part;
    const vs_battle_charInitData* armed = (const vs_battle_charInitData*)table[entry].data;
    if (slot) {
        if (slot < 1 || slot > (two ? 11 : 15) || !slot_free(slot) || (two && !slot_free(slot + 4)))
            return snprintf(why, size, "slot %d is not free%s", slot, two ? " (with slot + 4: a two-part enemy)" : ""), 0;
        /* (the weapon model records are two for each of actors 0-9: game/battle/weapon_records.zig) */
        if (slot >= 10 && !two && (armed->weapon.blade.wepId || armed->shield.base.wepId))
            return snprintf(why, size, "%s carries a weapon or shield, and only slots 1 to 9 can hold one: pick a slot from 1 to 9",
                       table[entry].name), 0;
    } else {
        for (int j = 2; j < 10 && !slot; j++)
            if (slot_free(j) && (!two || slot_free(j + 4)))
                slot = j;
        if (!slot)
            return snprintf(why, size, "no free actor slot in 2-9%s", two ? " (with slot + 4)" : ""), 0;
    }
    int x, z;
    if (cell && cell[0] >= 0)
        x = cell[0] * 128 + 64, z = cell[1] * 128 + 64;
    else if (has_place)
        x = place[0], z = place[1];
    else { /* two tiles in front of Ashley */
        double a = (0xC00 - BODY(ashley)->facing) * 2 * 3.14159265358979 / 4096.0;
        x = BODY(ashley)->position.vx + (int)(256 * cos(a)), z = BODY(ashley)->position.vz + (int)(256 * sin(a));
        has_place = 1;
    }
    if (x < 0 || z < 0 || x >> 7 >= _zoneContext.tileColumns || z >> 7 >= _zoneContext.tileRows)
        return snprintf(why, size, "(%d, %d) is outside the room's %d x %d tiles", x, z, _zoneContext.tileColumns,
                   _zoneContext.tileRows), 0;
    unsigned bytes = 0;
    unsigned char* read = pc_asset_load(table[entry].zud, &bytes);
    if (!read)
        return snprintf(why, size, "%s could not be read", table[entry].zud), 0;
    /* (in the game's heap, as a room's ZUD is: the queue's places in it are state a save holds) */
    unsigned char* zud = VS_HEAP_BYTES_R(zud_file, bytes);
    if (zud)
        memcpy(zud, read, bytes);
    free(read);
    if (!zud)
        return snprintf(why, size, "no room in the heap for %s (%u bytes)", table[entry].zud, bytes), 0;
    const entry_t* t = &table[entry];
    memcpy(&job.data, t->data, RECORD);
    memset(job.spawn.bytes, 0, SPAWN);
    unsigned char* s = job.spawn.bytes;
    s[1] = 0x7F;            /* index: the mark replaces it */
    s[4] = (unsigned char)t->record, s[5] = (unsigned char)slot;
    s[12] = (unsigned char)(x >> 7), s[14] = (unsigned char)(z >> 7);
    memcpy(s + 16, t->settings, 8);
    s[0x23] = t->facing_rule, s[0x25] = t->variant, s[0x26] = t->pose;
    /* the room spawner's flags from the facing rule (vs_field_spawnRoomActors.zig); never retained after defeat */
    job.flags = t->facing_rule == 1 ? 0 : t->facing_rule == 2 ? 1 : 6;
    job.zud = zud, job.entry = entry, job.slot = slot, job.passive = passive, job.facing = facing;
    job.has_place = has_place, job.place[0] = x, job.place[1] = z;
    job.phase = QUEUE;
    snprintf(job.message, sizeof job.message, "spawning %s in slot %d", t->name, slot);
    return slot;
}
