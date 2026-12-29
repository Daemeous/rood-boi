#include "ui/ui_shell_state.h"
#include "ui/ui_loot_state.h"
#include "ui/ui_workshop_state.h"

#include "snapshot.h"
#include <type_traits>

namespace pc_ui {

static_assert(std::is_trivially_copyable<State>::value, "the saved shell must have plain state");
static_assert(std::is_trivially_copyable<LootView>::value, "the Loot screen's view is saved: plain state");
static_assert(std::is_trivially_copyable<WorkshopView>::value, "the Workshop's view is saved: plain state");

extern "C" {
State pc_ui_shell_state PC_SAVED_STATE = {};
// The screens' views (ui_loot.cpp, ui_workshop.cpp): the engine library holds no saved state, so their storage is here.
LootView pc_ui_loot_view PC_SAVED_STATE = {};
WorkshopView pc_ui_workshop_view PC_SAVED_STATE = {};
WorkshopView pc_ui_workshop_before PC_SAVED_STATE = {};
bool pc_ui_workshop_before_valid PC_SAVED_STATE = false;
}

} // namespace pc_ui
