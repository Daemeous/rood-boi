// Shared update counts loaded by the host before gameplay (pc/src/status_catalog.h).
const Timings = extern struct {
    attribute_modifiers: u8,
    movement_modifiers: u8,
    equipment_and_elements: u8,
    paralysis_and_numbness: u8,
    poison_pulse: u8,
    regeneration_pulse: u8,
};

pub extern fn pc_status_catalog_timings() *const Timings;
