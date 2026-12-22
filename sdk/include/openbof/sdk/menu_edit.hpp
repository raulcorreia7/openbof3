#pragma once

// SDK public re-export of the game-agnostic Select-to-Edit UI & overlay controller.
// Zero SDL3 dependency, zero game-specific tokens.

#include <engine/core/menu_edit.hpp>

namespace openbof::sdk {

using engine::core::MenuCommitEvent;
using engine::core::MenuEditMode;
using engine::core::MenuOptionRow;
using engine::core::SelectToEditController;

} // namespace openbof::sdk
