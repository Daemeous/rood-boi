/* Vagrant Story snapshot for the developer RPC `state` method (dev_rpc.c).
 * Compiled with the game headers so field offsets follow the decompilation. */
#include "game_pointer.h"
#include "psx_types.h"
#include "common.h"
#include "actor_model_state.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/3A1A0.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/target_block.h"
#include "../../pc/src/game/SLUS_010.40/main.h"

extern int vs_main_startState;
/* 146C.h: the room the player is in (the last door's destination). INITBTL
 * starts it from vs_state_savedEntryDoor, which then holds the saved location only: the
 * game copies the current room back into it when saving. */
extern int sprintf(char*, const char*, ...);
extern unsigned long strlen(const char*);
extern char* strcat(char*, const char*);
extern long lrintf(float);

#include "../../pc/src/game/BATTLE/BATTLE.PRG/ai_state.h"
#include "dev_state.h"
extern int pc_actor_subunit_offset(int index, int x, int y, int z, float out[3]) __attribute__((weak)); /* analog_move.c */
static void drawn_past(int slot, int x, int y, int z, float out[3])
{
    out[0] = out[1] = out[2] = 0;
    if (pc_actor_subunit_offset)
        pc_actor_subunit_offset(slot, x, y, z, out);
}
/* Actor records live in the guest heap; during the attract demo and room
 * transitions the slots can hold stale values, so only follow pointers that
 * lie in guest RAM (this runs every frame for the lights). */
void pc_dev_state(struct pc_dev_state* out)
{
    D_800F4538_t* player = vs_actors_actorRecords[0];
    vs_battle_actor* actor = vs_battle_actors[0];
    const vs_battle_actor2* stats = NULL;
    if (!pc_game_pointer_ok(player, sizeof *player))
        player = NULL;
    if (pc_game_pointer_ok(actor, sizeof *actor)) {
        const vs_battle_actor2* candidate = vs_battle_actorStats(actor);
        /* The HUD reads only the leading stats. Validate the same prefix through strength. */
        if (pc_game_pointer_ok(candidate, __builtin_offsetof(vs_battle_actor2, totalStrength)))
            stats = candidate;
    }
    out->valid = 1;
    const _mpdRoomDoorSection_t* location = vs_field_pendingDestinationDoor.zndId ? &vs_field_pendingDestinationDoor : &vs_state_savedEntryDoor;
    out->zone = location->zndId;
    out->room = location->mpdId;
    out->start_state = vs_main_startState;
    out->music_id = vs_main_getCurrentMusicId();
    out->music_slot = vs_main_soundData.currentMusicSlot;
    out->hp = stats ? stats->currentHP : 0;
    out->max_hp = stats ? stats->maxHP : 0;
    out->mp = stats ? stats->currentMP : 0;
    out->max_mp = stats ? stats->maxMP : 0;
    out->risk = stats ? stats->risk : 0;
    out->game_over = vs_main_stateFlags.gameOver;
    out->intro_state = vs_main_stateFlags.introState;
    out->has_player = player != NULL;
    if (player != NULL) {
        const vs_actors_ModelInstance* model = &vs_actors_recordAppearance(player)->instance;
        out->x = model->position.vx;
        out->y = model->position.vy;
        out->z = model->position.vz;
        out->facing = model->facing;
        float sub[3];
        drawn_past(0, out->x, out->y, out->z, sub);
        out->sub_x = sub[0], out->sub_y = sub[1], out->sub_z = sub[2];
    }
}
/* The room's characters (dev_state.h): the actor slots vs_actors_actorRecords[0..16]
 * that point into guest RAM; the radius is their drop shadow's
 * (shadowRadius, the field actor_shadow.c reads at 0x64c). */
int pc_dev_actors(struct pc_dev_actor* out, int max)
{
    int n = 0;
    for (int i = 0; i < 17 && n < max; i++) {
        D_800F4538_t* actor = vs_actors_actorRecords[i];
        if (!pc_game_pointer_ok(actor, sizeof *actor))
            continue;
        out[n].slot = i;
        float sub[3];
        const vs_actors_ModelInstance* model = &vs_actors_recordAppearance(actor)->instance;
        drawn_past(i, model->position.vx, model->position.vy, model->position.vz, sub);
        out[n].pos[0] = model->position.vx + sub[0];
        out[n].pos[1] = model->position.vy + sub[1];
        out[n].pos[2] = model->position.vz + sub[2];
        out[n].sub[0] = sub[0], out[n].sub[1] = sub[1], out[n].sub[2] = sub[2];
        out[n].height = actor->menuCameraHeightOffset;
        out[n].radius = actor->shadowRadius;
        out[n].facing = model->facing & 0xfff;
        out[n].weapon_drawn = model->weaponDrawn == 1;
        n++;
    }
    return n;
}
/* The actor slot whose record holds p (its model), or whose held weapon or shield record
 * (vs_battle_wepModels: drawn by vs_actors_buildWeaponBoneChain from the holder's bone; their own records, outside the
 * actor's) does while photo_ui.cpp actors_held is on; -1 none (actor_native.c: rood.ui.hide{actors}). */
extern int pc_photo_actors_held __attribute__((weak));
int pc_dev_actor_body_of(const void* p);

int pc_dev_actor_gear_of(const void* p)
{
    for (int i = 0; i < 20; i++) {
        vs_battle_wepModels_t* held = vs_battle_wepModels[i];
        if (pc_game_pointer_ok(held, sizeof *held) && (const char*)p >= (const char*)held
            && (const char*)p < (const char*)held + sizeof *held)
            return held->actorId;
    }
    return -1;
}

int pc_dev_actor_of(const void* p)
{
    int slot = pc_dev_actor_body_of(p);
    if (slot >= 0 || !&pc_photo_actors_held || !pc_photo_actors_held)
        return slot;
    return pc_dev_actor_gear_of(p);
}
/* The actor slot whose own record holds p (its model, not a weapon or shield it holds); -1 none. */
int pc_dev_actor_body_of(const void* p)
{
    for (int i = 0; i < 17; i++) {
        D_800F4538_t* actor = vs_actors_actorRecords[i];
        if (pc_game_pointer_ok(actor, sizeof *actor) && (const char*)p >= (const char*)actor
            && (const char*)p < (const char*)actor + sizeof *actor)
            return i;
    }
    return -1;
}
/* scene_submit.inc (in BATTLE's 146C.c, which knows the action record). */
extern int pc_battle_action(int* actor, int* action, int* phase, int* chain, int* type, int* plain, int aim[3],
    int* target);
int pc_dev_battle_action(struct pc_dev_action* out)
{
    int aim[3];
    if (!pc_battle_action(&out->actor, &out->action, &out->phase, &out->chain, &out->type, &out->plain, aim,
            &out->target))
        return 0;
    out->aim[0] = (float)aim[0], out->aim[1] = (float)aim[1], out->aim[2] = (float)aim[2];
    return 1;
}
extern int pc_battle_action_targets(int* out, int max);
int pc_dev_battle_targets(int* out, int max)
{
    return pc_battle_action_targets(out, max);
}
extern void pc_battle_camera_focus(int out[14]);
int pc_dev_battle_camera(struct pc_dev_camera* out)
{
    int v[14];
    pc_battle_camera_focus(v);
    if (v[0] < 0)
        return 0;
    out->state = v[0], out->mode = v[1];
    out->candidate = v[2], out->area = v[6], out->candidate_actor = v[2] ? v[13] : -1;
    for (int i = 0; i < 3; i++) {
        out->candidate_pos[i] = (float)v[3 + i];
        out->area_pos[i] = (float)v[7 + i];
        out->look_at[i] = (float)v[10 + i];
    }
    return 1;
}
void pc_rpc_state(char* out, unsigned size)
{
    struct pc_dev_state s = { 0 };
    char position[160] = "null";
    char actors[17 * 150 + 8] = "[";
    (void)size; /* the reply buffer is far larger than this fixed-size object */
    pc_dev_state(&s);
    struct pc_dev_actor list[17];
    int count = pc_dev_actors(list, 17);
    for (int i = 0; i < count; i++) /* each actor's game position (whole units) and the fraction of a unit it is drawn past it */
        sprintf(actors + strlen(actors), "%s{\"slot\":%d,\"x\":%d,\"y\":%d,\"z\":%d,\"sub\":[%.6f,%.6f,%.6f]}", i ? "," : "", list[i].slot,
            (int)lrintf(list[i].pos[0] - list[i].sub[0]), (int)lrintf(list[i].pos[1] - list[i].sub[1]), (int)lrintf(list[i].pos[2] - list[i].sub[2]),
            list[i].sub[0], list[i].sub[1], list[i].sub[2]);
    strcat(actors, "]");
    if (s.has_player)
        sprintf(position, "{\"x\":%d,\"y\":%d,\"z\":%d,\"facing\":%d,\"sub_x\":%.6f,\"sub_y\":%.6f,\"sub_z\":%.6f}", s.x, s.y, s.z, s.facing, s.sub_x, s.sub_y, s.sub_z);
    int used = sprintf(out,
        "{\"zone\":%d,\"room\":%d,\"start_state\":%d,\"music_id\":%d,\"music_slot\":%d,"
        "\"hp\":%d,\"max_hp\":%d,\"mp\":%d,\"max_mp\":%d,\"risk\":%d,\"game_over\":%d,"
        "\"intro_state\":%d,\"player\":%s,\"actors\":%s}",
        s.zone, s.room, s.start_state, s.music_id, s.music_slot, s.hp, s.max_hp, s.mp, s.max_mp,
        s.risk, s.game_over, s.intro_state, position, actors);
#ifdef VS_CALLO
    /* The Callo mod's companion (pc/src/game/BATTLE/BATTLE.PRG/mod/merlose.h) */
    extern int vs_mod_describe(char*);
    used += sprintf(out + used - 1, ",\"callo\":") - 1;
    used += vs_mod_describe(out + used);
    out[used++] = '}';
    out[used] = 0;
#endif
    (void)used;
}

/* RPC battle_state: the fields that make the battle's behaviour, by name, for every actor slot: the actor record,
 * its stats, its object and its AI state. A struct change moves them with it, so a comparison of two builds
 * (pc/tools/build_compare.py) needs no offsets. Pointers are left out (their values differ with the layout). */
extern vs_battle_aiState* vs_battle_aiActorAiStates[];
extern int randIndex;
struct json {
    char* p;
    char* end;
};
static void put(struct json* j, const char* key, long long value) /* (not %ld: Windows' prints 4 bytes, and an unsigned word came out negative) */
{
    if (j->p + 48 < j->end)
        j->p += sprintf(j->p, "\"%s\":%lld,", key, value);
}
#define F(j, o, field) put(j, #field, (long long)(o)->field)
/* The gimmick's leading fields as read by battle_state. Keep the RPC's
 * original key names and raw packed flags for comparisons with older builds. */
typedef struct {
    char boneCount;
    char reserved1;
    char reserved2;
    char reserved3;
    int reserved4;
    u_int motionFlags;
    u_int supportFlags;
    u_char reserved10;
    signed char delay;
    u_char parent;
    u_char linkedGimmick;
    int reserved14;
    short rotationTicks;
    short mode;
    short positionX;
    short positionY;
    short positionZ;
    short reserved22;
    short rotationX;
    short rotationY;
    u_char transformAndBones[__builtin_offsetof(D_800F45E0_t, modelData)
        + sizeof(D_800F4538_t2[42]) - __builtin_offsetof(D_800F45E0_t, rotationZWord)];
    u_int poseFlags;
} gimmick_state_record;

_Static_assert(__builtin_offsetof(gimmick_state_record, motionFlags) == 8, "gimmick motion flags");
_Static_assert(__builtin_offsetof(gimmick_state_record, supportFlags) == 12, "gimmick support flags");
_Static_assert(__builtin_offsetof(gimmick_state_record, parent) ==
    __builtin_offsetof(D_800F45E0_t, parent), "gimmick parent");
_Static_assert(__builtin_offsetof(gimmick_state_record, positionX) ==
    __builtin_offsetof(D_800F45E0_t, positionX), "gimmick position");
_Static_assert(__builtin_offsetof(gimmick_state_record, transformAndBones) ==
    __builtin_offsetof(D_800F45E0_t, rotationZWord), "gimmick RPC header size");
_Static_assert(__builtin_offsetof(gimmick_state_record, poseFlags) ==
    __builtin_offsetof(D_800F45E0_t, modelData) + sizeof(D_800F4538_t2[42]), "gimmick pose flags");

/* The effect runtime (the script nodes of vs_effects_primaryInstances and their particles), by value: a 64-bit FNV-1a of each node's
 * records and, per particle, its numbers as text. Pointers are left out, so two builds with different layouts
 * agree when the effects do (build_compare.py compares them step by step). */
static unsigned long long fnv(const void* data, unsigned size)
{
    unsigned long long h = 1469598103934665603ull;
    for (unsigned i = 0; i < size; ++i)
        h = (h ^ ((const unsigned char*)data)[i]) * 1099511628211ull;
    return h;
}
static void effect_nodes(struct json* j)
{
    j->p += sprintf(j->p, ",\"effects\":[");
    int count = 0;
    for (vs_effects_EffectInstance* n = vs_effects_primaryInstances; n && count < 64 && pc_game_pointer_ok(n, sizeof *n); n = n->next, ++count) {
        if (j->p + 8192 > j->end)
            break;
        j->p += sprintf(j->p, "{");
        /* Keep the existing JSON keys for build_compare across builds. */
        put(j, "unk8", (long long)n->particleCount); put(j, "unk9", (long long)n->priority);
        put(j, "unkA", n->cursor);
        put(j, "word14", *(unsigned*)(n->registers + 4));
        for (int i = 0; i < 4; ++i)
            j->p += sprintf(j->p, "\"unk10_%d\":%d,", i, n->registers[i]);
        for (int i = 0; i < 16; ++i) {
            func_800CE714_t2_2* e = &n->transforms[i];
            j->p += sprintf(j->p, "\"entry%d\":\"%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%llx,%llx\",", i, e->rotationXY, e->rotationZAndFlags,
                e->reserved8, e->reservedAndFrame, e->reserved10, e->reserved14, e->reserved18, e->positionX, e->positionY, e->positionZ, e->positionPad, e->reserved2C,
                e->reserved30, e->actor, e->bone, e->targetActor, e->targetBone, e->savedPad, fnv(&e->world, sizeof e->world + sizeof e->view),
                fnv(e->attachmentFacingAndSavedXYZ, sizeof e->attachmentFacingAndSavedXYZ + 2 + sizeof e->splineControls));
        }
        put(j, "t3a", n->context.effectId); put(j, "t3b", n->context.phase); put(j, "t3c", n->context.parameter);
        j->p += sprintf(j->p, "\"particles\":[");
        int k = 0;
        for (func_800D2904_t* p = n->particles; p && k < 96 && pc_game_pointer_ok(p, sizeof *p); p = p->next, ++k) {
            if (j->p + 512 > j->end)
                break;
            j->p += sprintf(j->p, "\"%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%llx,%u,%d,%d,%d,%d,%d,%d\",",
                p->mass, p->gravityScale, p->positionX, p->positionY, p->positionZ, p->velocity[0], p->velocity[1], p->velocity[2], p->force[0],
                p->force[1], p->force[2], p->acceleration[0], p->acceleration[1], p->acceleration[2], p->flags, p->lifetime,
                fnv(&p->sprite, 0x18), p->transparencyCurve | p->variant << 8 | p->reserved61High << 12, p->attractionTarget[0], p->attractionTarget[1], p->attractionTarget[2], p->transformIndex,
                p->endEvent, p->tickEvent);
        }
        j->p += sprintf(j->p, "\"end\"]},");
    }
    j->p += sprintf(j->p, "{}]");
}
void pc_rpc_battle_state(char* out, unsigned size)
{
    struct json j = { out, out + size };
    j.p += sprintf(j.p, "{\"rand\":%d,\"actors\":[", randIndex);
    for (int i = 0; i < 17; ++i) {
        vs_battle_actor* a = i < 16 ? vs_battle_actors[i] : NULL;
        D_800F4538_t* o = vs_actors_actorRecords[i];
        vs_battle_aiState* s = i < 16 ? vs_battle_aiActorAiStates[i] : NULL;
        if (!pc_game_pointer_ok(a, sizeof *a))
            a = NULL;
        if (!pc_game_pointer_ok(o, sizeof *o))
            o = NULL;
        if (!pc_game_pointer_ok(s, sizeof *s))
            s = NULL;
        if (!a && !o && !s)
            continue;
        j.p += sprintf(j.p, "{");
        if (a) {
            j.p += sprintf(j.p, "\"actor\":{");
            F(&j, a, id);
            put(&j, "unk8", (long long)a->commandState);
            put(&j, "unk9", (long long)a->commandOpcode);
            put(&j, "unkA", (long long)a->commandTarget);
            put(&j, "unkB", (long long)a->commandFlags);
            put(&j, "unkC", (long long)a->commandArg0);
            put(&j, "unk10", a->commandArg1.s32);
            put(&j, "unk14", (long long)a->commandArg2);
            put(&j, "unk18", (long long)a->modelId); F(&j, a, subType); put(&j, "unk1C", (long long)a->allegiance);
            F(&j, a, weaponDrawn); F(&j, a, defeated); put(&j, "flags30", a->flags30.raw); put(&j, "unk34", (long long)a->spawnAiSettings);
            put(&j, "unk38", (long long)a->aiSettings); put(&j, "unk40", (long long)a->allocationKind);
            const vs_battle_actor2* t = vs_battle_actorStats(a);
            if (pc_game_pointer_ok(t, sizeof *t)) {
                F(&j, t, currentHP); F(&j, t, currentMP); F(&j, t, statuses);
            }
            j.p += sprintf(j.p, "\"end\":0},");
        }
        if (o) {
            const vs_actors_RecordAppearance* appearance = vs_actors_recordAppearance(o);
            const vs_actors_ModelInstance* instance = &appearance->instance;
            const vs_actors_ModelDrawState* draw = (const void*)instance;
            j.p += sprintf(j.p, "\"object\":{");
            put(&j, "x", instance->position.vx); put(&j, "y", instance->position.vy); put(&j, "z", instance->position.vz);
            put(&j, "angleX", instance->rotationX); F(&j, instance, facing); put(&j, "angleZ", instance->rotationZ);
            put(&j, "tileX", instance->currentTileX); put(&j, "tileZ", instance->currentTileZ);
            put(&j, "flags8", draw->motionFlags); put(&j, "flagsC", draw->supportFlags);
            put(&j, "flags5AC", appearance->poseFlags); F(&j, o, animationId); put(&j, "unk5B9", appearance->runSpeed); put(&j, "unk5BA", appearance->walkSpeed);
            put(&j, "unk5BC", appearance->animationFrameCount); put(&j, "unk6E6", (long long)o->modelId); F(&j, o, companionSlot); put(&j, "unk18D2", appearance->pendingTargetX); put(&j, "unk18D4", appearance->pendingTargetZ);
            F(&j, &o->pose, frame); put(&j, "unk542", (long long)o->pose.nextEventFrame); F(&j, &o->blendPose, frame); put(&j, "unk542", (long long)o->blendPose.nextEventFrame);
            put(&j, "unk6EE", appearance->platformOffsetX); put(&j, "unk6EF", appearance->platformOffsetZ);
            j.p += sprintf(j.p, "\"end\":0},");
        }
        D_800F45E0_t* q = i < 16 ? vs_field_gimmickInstances[i] : NULL;
        if (pc_game_pointer_ok(q, sizeof *q)) {
            j.p += sprintf(j.p, "\"model\":{");
            const gimmick_state_record* model = (const gimmick_state_record*)q;
            put(&j, "unk0", model->boneCount); put(&j, "unk1", model->reserved1);
            put(&j, "unk12", model->parent); put(&j, "unk13", model->linkedGimmick);
            put(&j, "unk1A", model->mode);
            put(&j, "unk1C", model->positionX); put(&j, "unk1E", model->positionY); put(&j, "unk20", model->positionZ);
            put(&j, "unk22", model->reserved22);
            put(&j, "unk24", model->rotationX); put(&j, "unk26", model->rotationY);
            put(&j, "flags8", model->motionFlags); put(&j, "flagsC", model->supportFlags);
            put(&j, "flags5AC", model->poseFlags);
            j.p += sprintf(j.p, "\"end\":0},");
        }
        if (s) {
            j.p += sprintf(j.p, "\"ai\":{");
            put(&j, "flags0", s->flags0.word); put(&j, "flags4", s->flags4.word); put(&j, "flags8", s->flags8.word);
            put(&j, "flagsC", s->flagsC.word); F(&j, s, flagE); F(&j, s, flagF); put(&j, "unk10", s->resourceStatusRestricted); put(&j, "unk11", s->lowMp);
            put(&j, "unk12", s->lowHp); F(&j, s, flag13); put(&j, "unk14", s->perceptionSkipped); F(&j, s, target16); F(&j, s, maxActionCost);
            put(&j, "unk18", s->alerted); F(&j, s, dead); F(&j, s, flag20); F(&j, s, f21); F(&j, s, f23); F(&j, s, f24);
            F(&j, s, allowFallback); F(&j, s, field2A); F(&j, s, special); F(&j, s, f2C); F(&j, s, f2D);
            put(&j, "tile", s->tile.raw); put(&j, "unk3C", s->rememberedTargetTile); put(&j, "unk40", s->targetMemoryFrames); F(&j, s, options); F(&j, s, timer44);
            put(&j, "px", s->position.xyz[0]); put(&j, "py", s->position.xyz[1]); put(&j, "pz", s->position.xyz[2]);
            F(&j, s, radius); F(&j, s, timer8E); F(&j, s, timer98); F(&j, s, rangeSquared); F(&j, s, step);
            F(&j, s, distance); F(&j, s, delay); F(&j, s, rate); F(&j, s, row); put(&j, "unk124", s->previousCommandOpcode); put(&j, "unk125", s->locomotionMode);
            F(&j, s, mode12D); F(&j, s, timer13A); F(&j, s, heading); F(&j, s, moveX);
            j.p += sprintf(j.p, "\"end\":0},");
        }
        j.p += sprintf(j.p, "\"slot\":%d},", i);
    }
    j.p += sprintf(j.p, "{}]");
    effect_nodes(&j);
    j.p += sprintf(j.p, "}");
}

/* The loaded room's blocks for the host units (room_effects.c, scene_capture.c): the geometry block and the
 * texture-effects section with their lengths, and whether a room is loaded. */
int pc_room_loaded(void)
{
    return vs_battle_roomData.isLoaded == 1;
}
const unsigned char* pc_room_geometry(unsigned* length)
{
    *length = vs_battle_roomData.header.geometrySectionLen;
    return (const unsigned char*)vs_battle_roomData.geometrySection;
}
const unsigned char* pc_room_effects(unsigned* length)
{
    *length = vs_battle_roomData.header.textureEffectsSectionLen;
    return (const unsigned char*)vs_battle_roomData.textureEffectsSection;
}
/* The frozen tint of moving platforms (vs_field_setPlatformFreezeAppearance, 146C.c): while vs_field_isPlatformFreezeTintActive is
 * set, each section 12 entry with swapsColorsWhenFrozen shows its scene object's geometry with red and green swapped. The game kept
 * it by swapping the bytes of the block the group draws (vs_field_swapRoomGeometryRedGreen, retired): groups that share a block
 * shared the swap, and two entries naming one block undid each other. The renderers read it here: 1 when the geometry block at
 * byte `offset` of the room's geometry section is drawn tinted. */
extern char vs_field_isPlatformFreezeTintActive;
_Static_assert(sizeof(_mpdRoomSection12) == 184, "a section 12 entry is 184 bytes, as the game counts them");
int pc_room_block_tinted(unsigned offset)
{
    const unsigned char* geometry = (const unsigned char*)vs_battle_roomData.geometrySection;
    const _mpdRoomSection12* platform = vs_battle_roomData.section12;
    if (!vs_field_isPlatformFreezeTintActive || !geometry || !platform)
        return 0;
    unsigned groups = *(const unsigned*)geometry, entries = vs_battle_roomData.header.section12Len / sizeof *platform, odd = 0;
    for (unsigned i = 0; i < entries; i++)
        if (platform[i].swapsColorsWhenFrozen && platform[i].sceneObjectId < groups
            && *(const unsigned*)(geometry + 4 + platform[i].sceneObjectId * 0x40 + 0x1c) == offset)
            odd ^= 1;
    return (int)odd;
}
/* Which room groups the room's own data moves, by their three writers: a moving platform (section 12, its sceneObjectId:
 * vs_field_updateMovingPlatforms), a swing (a door, a tilt, a swinging piece: the kind 6 records of the texture effects
 * section, their geometryOffset: vs_field_updateRoomRotationEffect) and a section D script's objects (their ids:
 * vs_field_writeRoomEffectTransform). Worked out once per loaded room; 1 when group `index` is one of them. */
/* (the host's, not saved state: worked out from the room's data at the first question, which the renderer's work decides the time of) */
static u_char moving_groups[4096] __attribute__((section(".data.rood_host")));
static unsigned moving_for __attribute__((section(".data.rood_host"))); /* the room it was worked out for: a hash of its geometry block's first words and its sections' lengths */
int pc_room_group_moves(unsigned index)
{
    const unsigned char* geometry = (const unsigned char*)vs_battle_roomData.geometrySection;
    if (!geometry || vs_battle_roomData.isLoaded != 1)
        return 0;
    unsigned groups = *(const unsigned*)geometry, key = 2166136261u;
    for (unsigned i = 0; i < 8 && i * 4 + 4 <= vs_battle_roomData.header.geometrySectionLen; i++)
        key = (key ^ ((const unsigned*)geometry)[i]) * 16777619u;
    key = (key ^ vs_battle_roomData.header.textureEffectsSectionLen) * 16777619u;
    key = (key ^ vs_battle_roomData.header.sectionDLen) * 16777619u;
    key = ((key ^ vs_battle_roomData.header.section12Len) * 16777619u) | 1;
    if (moving_for != key) {
        moving_for = key;
        for (unsigned i = 0; i < sizeof moving_groups; i++)
            moving_groups[i] = 0;
        const _mpdRoomSection12* platform = vs_battle_roomData.section12;
        for (unsigned i = 0; platform && i < vs_battle_roomData.header.section12Len / sizeof *platform; i++)
            if (platform[i].sceneObjectId < groups && platform[i].sceneObjectId < 4096)
                moving_groups[platform[i].sceneObjectId] = 1;
        static const int sizes[7] = { 24, 20, 32, 0, 0, 0, 36 }; /* (vs_field_initializeRoomEffects) */
        const unsigned char* effect = (const unsigned char*)vs_battle_roomData.textureEffectsSection;
        for (unsigned at = 0, length = vs_battle_roomData.header.textureEffectsSectionLen; effect && at + 8 <= length;) {
            unsigned kind = effect[at + 6];
            if (kind >= 7 || !sizes[kind])
                break;
            int offset = *(const int*)(effect + at);
            if (kind == 6 && offset >= 4 && (offset - 4) % 0x40 == 0 && (unsigned)(offset - 4) / 0x40 < groups)
                moving_groups[(offset - 4) / 0x40] = 1;
            at += (unsigned)sizes[kind];
        }
        const unsigned char* script = (const unsigned char*)vs_battle_roomData.sectionD;
        for (unsigned at = 0, length = vs_battle_roomData.header.sectionDLen; script && at + 4 <= length;) {
            unsigned count = script[at];
            for (unsigned k = 0; k < count && at + 4 + k < length; k++) {
                int id = (signed char)script[at + 4 + k];
                if (id >= 0 && (unsigned)id < groups)
                    moving_groups[id] = 1;
            }
            at += count & 3 ? count + 8 - (count & 3) : count + 4;
            for (;;) { /* its commands, to the empty one (opcode 11's size is its header's) */
                if (at + 4 > length)
                    return index < 4096 && moving_groups[index];
                short size = *(const short*)(script + at), opcode = *(const short*)(script + at + 2);
                if (opcode == 11)
                    size = 4;
                if (size <= 0)
                    break;
                at += (unsigned)size;
            }
            at += 4;
        }
    }
    return index < 4096 && moving_groups[index];
}
/* Changes when any block's tint does (a capture or mesh follows it). */
unsigned pc_room_tint_signature(void)
{
    const unsigned char* geometry = (const unsigned char*)vs_battle_roomData.geometrySection;
    const _mpdRoomSection12* platform = vs_battle_roomData.section12;
    if (!vs_field_isPlatformFreezeTintActive || !geometry || !platform)
        return 0;
    unsigned groups = *(const unsigned*)geometry, entries = vs_battle_roomData.header.section12Len / sizeof *platform, hash = 2166136261u;
    for (unsigned i = 0; i < entries; i++)
        if (platform[i].swapsColorsWhenFrozen && platform[i].sceneObjectId < groups)
            hash = (hash ^ *(const unsigned*)(geometry + 4 + platform[i].sceneObjectId * 0x40 + 0x1c)) * 16777619u;
    return hash;
}
const unsigned* pc_room_light_table(int* enabled)
{
    *enabled = (signed char)vs_battle_roomData.isLoaded;
    return (const unsigned*)vs_battle_roomData.lightingSection;
}

/* The zone and room the game loaded (event_scripts.cpp names a room's scripts by them). */
void pc_event_loaded_room(int* zone, int* room)
{
    *zone = _zoneContext.zndId;
    *room = _zoneContext.mapId;
}
