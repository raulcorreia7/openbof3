#pragma once

// SDK public re-export of the game-agnostic Select-to-Edit UI & overlay controller.
// Zero SDL3 dependency, zero game-specific tokens.

#include <engine/base/menu_edit.hpp>

namespace openbof {

using core::MenuCommitEvent;
using core::MenuEditMode;
using core::MenuOptionRow;
using core::SelectToEditController;

} // namespace openbof
