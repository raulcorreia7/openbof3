#include <engine/client/ui.hpp>

#include <doctest/doctest.h>
#include <iostream>

namespace {

using namespace engine::client;
using namespace engine::core::literals;

TEST_CASE("menu_edit_test: test_browse_never_mutates_and_select_to_edit_lifecycle") {
    UiSelectToEditController ctrl;
    ctrl.rows.push_back(UiOptionRow{"opt.volume"_id, "Master Volume", 80, 0, 100, 10, 80, false, true, false});
    ctrl.rows.push_back(UiOptionRow{"opt.mode"_id, "Display Mode", 0, 0, 3, 1, 0, true, true, false});
    ctrl.rows.push_back(UiOptionRow{"opt.readonly"_id, "Build Version", 1, 0, 1, 1, 1, false, false, false});

    // Stray Left/Right while browsing MUST be a strict no-op (zero mutations!)
    REQUIRE_MESSAGE(!ctrl.is_editing(), "controller must start in Browse mode");
    REQUIRE_MESSAGE(!ctrl.adjust_horizontal(1), "Right while browsing must return false");
    REQUIRE_MESSAGE(!ctrl.adjust_horizontal(-1), "Left while browsing must return false");
    REQUIRE_MESSAGE((ctrl.rows[0].value == 80 && ctrl.rows[0].draft_value == 80), "Browse mutated row 0!");
    REQUIRE_MESSAGE(!ctrl.cancel(), "Cancel in Browse must return false (allow caller to pop overlay)");

    // Confirm on editable row enters Editing mode with active indicator
    REQUIRE_MESSAGE(!ctrl.confirm().has_value(), "Confirm in Browse should enter Editing without committing");
    REQUIRE_MESSAGE((ctrl.is_editing() && ctrl.is_editing_row(0u)), "row 0 must be active editing row");
    REQUIRE_MESSAGE((ctrl.rows[0].active_edit_indicator && ctrl.rows[0].format_value_display() == "[EDIT] < 80 >"),
                    "active edit indicator missing");

    // Vertical movement is locked while Editing
    REQUIRE_MESSAGE((!ctrl.move_vertical(1) && ctrl.cursor == 0u), "vertical movement must be locked while Editing");

    // Left/Right adjusts draft only; committed value untouched until Confirm
    REQUIRE_MESSAGE(ctrl.adjust_horizontal(-2), "Left in Editing must adjust draft");
    REQUIRE_MESSAGE((ctrl.rows[0].draft_value == 60 && ctrl.rows[0].value == 80),
                    "draft edited without mutating live value");
    REQUIRE_MESSAGE(ctrl.rows[0].format_value_display() == "[EDIT] < 60 >", "draft indicator did not update");

    // Cancel reverts draft and returns to Browse
    REQUIRE_MESSAGE(ctrl.cancel(), "Cancel in Editing must return true");
    REQUIRE_MESSAGE((!ctrl.is_editing() && !ctrl.rows[0].active_edit_indicator), "Cancel did not exit Editing");
    REQUIRE_MESSAGE((ctrl.rows[0].value == 80 && ctrl.rows[0].draft_value == 80), "Cancel did not revert draft");

    // Re-enter Editing, adjust, and Confirm to commit!
    (void)ctrl.confirm();
    REQUIRE_MESSAGE(ctrl.adjust_horizontal(1), "Right in Editing failed");
    const auto committed = ctrl.confirm();
    REQUIRE_MESSAGE((committed.has_value() && committed->row_id == "opt.volume"_id && committed->old_value == 80 &&
                     committed->new_value == 90),
                    "Confirm in Editing did not commit new value");
    REQUIRE_MESSAGE((!ctrl.is_editing() && ctrl.rows[0].value == 90 && !ctrl.rows[0].active_edit_indicator),
                    "post-commit state invalid");

    // Move to wrapping enum row and test wrap-around
    REQUIRE_MESSAGE((ctrl.move_vertical(1) && ctrl.cursor == 1u), "move_vertical to row 1 failed");
    (void)ctrl.confirm();
    REQUIRE_MESSAGE((ctrl.adjust_horizontal(-1) && ctrl.rows[1].draft_value == 3), "wrap-around Left failed");
    const auto committed_mode = ctrl.confirm();
    REQUIRE_MESSAGE((committed_mode.has_value() && committed_mode->new_value == 3 && ctrl.rows[1].value == 3),
                    "wrap-around commit failed");

    // Read-only row cannot enter Editing
    REQUIRE_MESSAGE((ctrl.move_vertical(1) && ctrl.cursor == 2u), "move_vertical to read-only row failed");
    REQUIRE_MESSAGE((!ctrl.confirm().has_value() && !ctrl.is_editing()), "read-only row must not enter Editing");

    std::cout << "[engine_client_menu_edit] PASS (browse=0 mutations, edit lock, cancel revert, confirm commit)\n";
}

} // namespace
