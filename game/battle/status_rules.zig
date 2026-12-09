//! Immutable applicability and limb rules from the local battle catalog.
const Rule = extern struct {
    subject_mask: c_int,
    replacement_mask: c_int,
    blocking_mask: c_int,
};

const Rules = extern struct {
    status: [32]Rule,
    limb_injury_status: [4]u32,
    limb_expiry_mask: [4]c_int,
};

pub extern fn pc_status_catalog_rules() *const Rules;

pub fn rule(status: c_int) *const Rule {
    return &pc_status_catalog_rules().status[@intCast(status)];
}
