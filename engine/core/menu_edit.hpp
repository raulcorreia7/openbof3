#pragma once

// Game-agnostic explicit Select-to-Edit UI & overlay interaction controller.
// Rule: stray Left/Right presses while browsing rows NEVER mutate values.
// To change any value, the user must explicitly Confirm/Select to enter Editing mode,
// adjust the draft with Left/Right (vertical row movement is locked), then Confirm to commit or Cancel to revert.

#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>

#include <vector>

namespace core {

enum class MenuEditMode : u8 {
    Browse = 0,
    Editing,
};

struct MenuOptionRow {
    StrID id;
    Str label;
    i32 value = 0;
    i32 min_value = 0;
    i32 max_value = 1;
    i32 step = 1;
    i32 draft_value = 0;
    bool wrap = false;
    bool editable = true;
    bool active_edit_indicator = false;

    [[nodiscard]] Str FormatValueDisplay() const;
};

struct MenuCommitEvent {
    StrID row_id;
    i32 old_value = 0;
    i32 new_value = 0;
};

struct MenuEditSystem {
    std::vector<MenuOptionRow> rows;
    usize cursor = 0;
    MenuEditMode mode = MenuEditMode::Browse;
    Opt<usize> editing_row;

    [[nodiscard]] bool IsEditing() const noexcept { return mode == MenuEditMode::Editing; }

    [[nodiscard]] bool IsEditingRow(usize index) const noexcept {
        return mode == MenuEditMode::Editing && editing_row.has_value() && *editing_row == index;
    }

    bool MoveVertical(i32 delta) noexcept;

    // Strictly NO-OP while browsing (zero value mutation). Adjusts draft_value only while Editing.
    bool AdjustHorizontal(i32 delta) noexcept;

    // In Browse: enters Editing on current editable row and activates its edit indicator.
    // In Editing: commits draft_value -> value, clears indicator, exits to Browse, returns commit event.
    Opt<MenuCommitEvent> Confirm() noexcept;

    // In Editing: discards draft_value (reverts to committed value), clears indicator, exits to Browse.
    // In Browse: returns false so caller can pop/close the overlay.
    bool Cancel() noexcept;
};

} // namespace core
