#include "ui/ui_shell_state.h"

#include "snapshot.h"
#include <type_traits>

namespace pc_ui {

static_assert(std::is_trivially_copyable<State>::value, "the saved shell must have plain state");

extern "C" {
State pc_ui_shell_state PC_SAVED_STATE = {};
}

} // namespace pc_ui
