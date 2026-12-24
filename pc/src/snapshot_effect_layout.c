#include "game/BATTLE/BATTLE.PRG/5BF94.h"
#include "snapshot_effect_layout.h"
#include "sound_stream.h"

extern vs_effects_EffectInstance* vs_effects_secondaryInstances;
extern int vs_effects_usedParticleCount;
extern func_800D2904_t* vs_effects_particlePool;
extern int vs_effects_updateBoneTrail(func_800D4910_t*, u_int, int);
extern const __SIZE_TYPE__ pc_snapshot_bone_trail_bytes;
extern int plg047_pc_snapshot_vulcan_lance_layout(effectExec, snapshot_effect_payload_layout*);
extern void* const pc_plg_entry_points[];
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
    return plg047_pc_snapshot_vulcan_lance_layout(callback, out);
}

int pc_snapshot_effect_resume_mode(void)
{
    if (pc_sound_stream_bytes_left())
        return SNAPSHOT_EFFECTS_PINNED;
    /* (no effect running yet, but the pool taken and the package loaded: a cast between its plug-in's read and its first
     * instance. Their links are places in the heap that only a live effect's encoding names: the state keeps its addresses.) */
    if (!vs_effects_primaryInstances && !vs_effects_secondaryInstances)
        return vs_effects_particlePool ? SNAPSHOT_EFFECTS_PINNED : SNAPSHOT_EFFECTS_IDLE;
    if (!vs_effects_particlePool)
        return SNAPSHOT_EFFECTS_PINNED;
    int attachments = 0;
    const vs_effects_EffectInstance* lists[] = { vs_effects_primaryInstances, vs_effects_secondaryInstances };
    for (unsigned i = 0; i < sizeof lists / sizeof *lists; i++) {
        for (const vs_effects_EffectInstance* instance = lists[i]; instance; instance = instance->next) {
            for (const func_800D4910_t* node = instance->context.renderer; node; node = node->next) {
                snapshot_effect_payload_layout layout;
                if (!pc_snapshot_effect_payload(&node->renderer, 0, &layout))
                    return SNAPSHOT_EFFECTS_PINNED;
                attachments = 1;
            }
        }
    }
    return attachments || vs_effects_usedParticleCount ?
        SNAPSHOT_EFFECTS_RELOCATABLE : SNAPSHOT_EFFECTS_PINNED;
}
