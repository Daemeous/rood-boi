#include "game/BATTLE/BATTLE.PRG/5BF94.h"
#include "snapshot_effect_layout.h"

extern vs_effects_EffectInstance* vs_effects_secondaryInstances;
extern func_800D2904_t* vs_effects_particlePool;
extern int vs_effects_updateBoneTrail(func_800D4910_t*, u_int, int);
extern const __SIZE_TYPE__ pc_snapshot_bone_trail_bytes;
extern void* const pc_plg_entry_points[];
extern const void* const pc_plg_entry_payloads[]; /* (beside each entry: its payload's shape, EFFECT/payloadLayout.h, or 0) */
extern const unsigned pc_plg_entry_count;

#define FIELD(type, member) __builtin_offsetof(type, member)

const snapshot_effect_layout pc_snapshot_effect_layout = {
    .particle_bytes = sizeof(func_800D2904_t),
    .particle_chain = {
        FIELD(func_800D2904_t, previous),
        FIELD(func_800D2904_t, next),
    },
    .particle_sprite = {
        FIELD(func_800D2904_t, sprite) + FIELD(func_800D6CF_t, program),
        FIELD(func_800D2904_t, sprite) + FIELD(func_800D6CF_t, textureInfo),
    },
    .instance_bytes = sizeof(vs_effects_EffectInstance),
    .instance_next = FIELD(vs_effects_EffectInstance, next),
    .instance_links = {
        FIELD(vs_effects_EffectInstance, previous),
        FIELD(vs_effects_EffectInstance, script),
    },
    .instance_particles = FIELD(vs_effects_EffectInstance, particles),
    .instance_timeline = FIELD(vs_effects_EffectInstance, context) + FIELD(D_800F53B8_t3, timeline),
    .instance_renderer = FIELD(vs_effects_EffectInstance, context) + FIELD(D_800F53B8_t3, renderer),
    .renderer_bytes = sizeof(func_800D4910_t),
    .renderer_next = FIELD(func_800D4910_t, next),
    .renderer_callback = FIELD(func_800D4910_t, renderer),
    .renderer_payload = FIELD(func_800D4910_t, state),
    .timeline_bytes = FIELD(vs_effects_EffectTimeline, tracks),
    .timeline_count = FIELD(vs_effects_EffectTimeline, trackCount),
    .track_bytes = sizeof(func_800D5780_t),
    .track_keys = FIELD(func_800D5780_t, keys),
    .package_bytes = sizeof(D_800F569C_t),
    .package_links = {
        FIELD(D_800F569C_t, block5Data),
        FIELD(D_800F569C_t, curveBlock),
        FIELD(D_800F569C_t, block8Data),
        FIELD(D_800F569C_t, block1Data),
        FIELD(D_800F569C_t, block2Data),
        FIELD(D_800F569C_t, block9Data),
        FIELD(D_800F569C_t, block10Data),
        FIELD(D_800F569C_t, block3Data),
        FIELD(D_800F569C_t, block11Data),
        FIELD(D_800F569C_t, block12Data),
        FIELD(D_800F569C_t, block13Data),
        FIELD(D_800F569C_t, targetData),
    },
    .package_curves = FIELD(D_800F569C_t, curves),
    .package_tables = FIELD(D_800F569C_t, block1Tables),
};

/* Use the linked plug-in catalog. The game's eight active slots may refer
 * to a different effect from one of the instances still on the list. */
int pc_snapshot_effect_callback_link(void* field, int encode)
{
    __UINTPTR_TYPE__ value;
    __builtin_memcpy(&value, field, sizeof value);
    if (!value)
        return 1;

    const __UINTPTR_TYPE__ bone = (__UINTPTR_TYPE__)vs_effects_updateBoneTrail;
    const unsigned bone_id = pc_plg_entry_count + 1;
    if (encode) {
        unsigned id = 0;
        if (value == bone)
            id = bone_id;
        else {
            for (unsigned i = 0; i < pc_plg_entry_count; ++i) {
                if ((__UINTPTR_TYPE__)pc_plg_entry_points[i] == value) {
                    id = i + 1;
                    break;
                }
            }
        }
        value = id;
    } else if (value <= bone_id) {
        value = value == bone_id ? bone : (__UINTPTR_TYPE__)pc_plg_entry_points[value - 1];
    } else {
        return 0;
    }

    if (!value)
        return 0;
    __builtin_memcpy(field, &value, sizeof value);
    return 1;
}

int pc_snapshot_effect_payload(const void* field, int encoded, snapshot_effect_payload_layout* out)
{
    effectExec callback;
    __builtin_memcpy(&callback, field, sizeof callback);
    if (encoded && !pc_snapshot_effect_callback_link(&callback, 0))
        return 0;
    if (callback == vs_effects_updateBoneTrail) {
        *out = (snapshot_effect_payload_layout){ .bytes = pc_snapshot_bone_trail_bytes };
        return 1;
    }
    /* A renderer of the catalog with a payload line (PC_EFFECT_PAYLOAD_*): the shape beside its entry. Any other renderer has
     * none: its state keeps its addresses. */
    __UINTPTR_TYPE__ id = (__UINTPTR_TYPE__)callback;
    if (!pc_snapshot_effect_callback_link(&id, 1) || !id || id > pc_plg_entry_count || !pc_plg_entry_payloads[id - 1])
        return 0;
    *out = *(const snapshot_effect_payload_layout*)pc_plg_entry_payloads[id - 1];
    return 1;
}

/* How a state with the effects as they are now resumes, and why (snapshot.c resume_kind_now; RPC snapshot {action: "kind"}).
 * Idle: no pool and no instance. Relocatable: the pool taken, with any instances (none yet, between a cast's plug-in read and
 * its first instance; or some with no renderer attached and no particle in use): snapshot.c's effect_pool names the pool,
 * the packages, the instances and their renderers' payloads. Pinned, the state keeping its addresses: an instance with no
 * pool (nothing for the instances' particle links to be named against), or a renderer whose payload has no layout
 * (pc_snapshot_effect_payload: the bone trail's and Vulcan Lance's have one). */
int pc_snapshot_effect_resume_why(const char** why, void** renderer)
{
    *renderer = 0;
    if (!vs_effects_primaryInstances && !vs_effects_secondaryInstances && !vs_effects_particlePool)
        return *why = "idle", SNAPSHOT_EFFECTS_IDLE;
    if (!vs_effects_particlePool)
        return *why = "instance without a particle pool", SNAPSHOT_EFFECTS_PINNED;
    const vs_effects_EffectInstance* lists[] = { vs_effects_primaryInstances, vs_effects_secondaryInstances };
    for (unsigned i = 0; i < sizeof lists / sizeof *lists; i++) {
        for (const vs_effects_EffectInstance* instance = lists[i]; instance; instance = instance->next) {
            for (const func_800D4910_t* node = instance->context.renderer; node; node = node->next) {
                snapshot_effect_payload_layout layout;
                if (!pc_snapshot_effect_payload(&node->renderer, 0, &layout)) {
                    __builtin_memcpy(renderer, &node->renderer, sizeof *renderer);
                    return *why = "renderer payload without a layout", SNAPSHOT_EFFECTS_PINNED;
                }
            }
        }
    }
    return *why = "relocatable", SNAPSHOT_EFFECTS_RELOCATABLE;
}
