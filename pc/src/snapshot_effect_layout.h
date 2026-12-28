#ifndef ROOD_SNAPSHOT_EFFECT_LAYOUT_H
#define ROOD_SNAPSHOT_EFFECT_LAYOUT_H

enum snapshot_effect_resume_mode {
    SNAPSHOT_EFFECTS_IDLE,
    SNAPSHOT_EFFECTS_RELOCATABLE,
    SNAPSHOT_EFFECTS_REFUSED, /* instances with no particle pool: a save there is refused */
};

/* Game headers use a 32-bit size_t. Share the compiler's native size type. */
typedef struct {
    __SIZE_TYPE__ particle_bytes, particle_chain[2], particle_sprite[2];
    __SIZE_TYPE__ instance_bytes, instance_links[2], instance_next, instance_particles, instance_timeline, instance_renderer;
    __SIZE_TYPE__ renderer_bytes, renderer_next, renderer_callback, renderer_payload;
    __SIZE_TYPE__ timeline_bytes, timeline_count, track_bytes, track_keys;
    __SIZE_TYPE__ package_bytes, package_links[12], package_curves, package_tables;
} snapshot_effect_layout;

typedef struct {
    __SIZE_TYPE__ bytes, count;
    __SIZE_TYPE__ links[3];
} snapshot_effect_payload_layout;

#endif
