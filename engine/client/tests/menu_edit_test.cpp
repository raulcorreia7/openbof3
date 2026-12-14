#include <engine/client/ui.hpp>

#include <iostream>
#include <stdexcept>

namespace {

using namespace engine::client;
using namespace engine::core::literals;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

void test_browse_never_mutates_and_select_to_edit_lifecycle() {
    UiSelectToEditController ctrl;
    ctrl.rows.push_back(UiOptionRow{"opt.volume"_id, "Master Volume", 80, 0, 100, 10, 80, false, true, false});
    ctrl.rows.push_back(UiOptionRow{"opt.mode"_id, "Display Mode", 0, 0, 3, 1, 0, true, true, false});
    ctrl.rows.push_back(UiOptionRow{"opt.readonly"_id, "Build Version", 1, 0, 1, 1, 1, false, false, false});

    // Stray Left/Right while browsing MUST be a strict no-op (zero mutations!)
    check(!ctrl.is_editing(), "controller must start in Browse mode");
    check(!ctrl.adjust_horizontal(1), "Right while browsing must return false");
    check(!ctrl.adjust_horizontal(-1), "Left while browsing must return false");
    check(ctrl.rows[0].value == 80 && ctrl.rows[0].draft_value == 80, "Browse mutated row 0!");
    check(!ctrl.cancel(), "Cancel in Browse must return false (allow caller to pop overlay)");

    // Confirm on editable row enters Editing mode with active indicator
    check(!ctrl.confirm().has_value(), "Confirm in Browse should enter Editing without committing");
    check(ctrl.is_editing() && ctrl.is_editing_row(0u), "row 0 must be active editing row");
    check(ctrl.rows[0].active_edit_indicator && ctrl.rows[0].format_value_display() == "[EDIT] < 80 >",
          "active edit indicator missing");

    // Vertical movement is locked while Editing
    check(!ctrl.move_vertical(1) && ctrl.cursor == 0u, "vertical movement must be locked while Editing");

    // Left/Right adjusts draft only; committed value untouched until Confirm
    check(ctrl.adjust_horizontal(-2), "Left in Editing must adjust draft");
    check(ctrl.rows[0].draft_value == 60 && ctrl.rows[0].value == 80, "draft edited without mutating live value");
    check(ctrl.rows[0].format_value_display() == "[EDIT] < 60 >", "draft indicator did not update");

    // Cancel reverts draft and returns to Browse
    check(ctrl.cancel(), "Cancel in Editing must return true");
    check(!ctrl.is_editing() && !ctrl.rows[0].active_edit_indicator, "Cancel did not exit Editing");
    check(ctrl.rows[0].value == 80 && ctrl.rows[0].draft_value == 80, "Cancel did not revert draft");

    // Re-enter Editing, adjust, and Confirm to commit!
    (void)ctrl.confirm();
    check(ctrl.adjust_horizontal(1), "Right in Editing failed");
    const auto committed = ctrl.confirm();
    check(committed.has_value() && committed->row_id == "opt.volume"_id && committed->old_value == 80 &&
              committed->new_value == 90,
          "Confirm in Editing did not commit new value");
    check(!ctrl.is_editing() && ctrl.rows[0].value == 90 && !ctrl.rows[0].active_edit_indicator,
          "post-commit state invalid");

    // Move to wrapping enum row and test wrap-around
    check(ctrl.move_vertical(1) && ctrl.cursor == 1u, "move_vertical to row 1 failed");
    (void)ctrl.confirm();
    check(ctrl.adjust_horizontal(-1) && ctrl.rows[1].draft_value == 3, "wrap-around Left failed");
    const auto committed_mode = ctrl.confirm();
    check(committed_mode.has_value() && committed_mode->new_value == 3 && ctrl.rows[1].value == 3,
          "wrap-around commit failed");

    // Read-only row cannot enter Editing
    check(ctrl.move_vertical(1) && ctrl.cursor == 2u, "move_vertical to read-only row failed");
    check(!ctrl.confirm().has_value() && !ctrl.is_editing(), "read-only row must not enter Editing");
}

} // namespace

int main() {
    try {
        test_browse_never_mutates_and_select_to_edit_lifecycle();
        std::cout << "[engine_client_menu_edit] PASS (browse=0 mutations, edit lock, cancel revert, confirm commit)\n";
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
