#pragma once

// Game-agnostic explicit Select-to-Edit UI & overlay interaction controller.
// Rule: stray Left/Right presses while browsing rows NEVER mutate values.
// To change any value, the user must explicitly Confirm/Select to enter Editing mode,
// adjust the draft with Left/Right (vertical row movement is locked), then Confirm to commit or Cancel to revert.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <algorithm>
#include <string>
#include <vector>

namespace engine::core {

enum class MenuEditMode : u8 {
    Browse = 0,
    Editing,
};

struct MenuOptionRow {
    StrId id;
    Str label;
    i32 value = 0;
    i32 min_value = 0;
    i32 max_value = 1;
    i32 step = 1;
    i32 draft_value = 0;
    bool wrap = false;
    bool editable = true;
    bool active_edit_indicator = false;

    [[nodiscard]] Str format_value_display() const {
        if (active_edit_indicator) {
            return "[EDIT] < " + std::to_string(draft_value) + " >";
        }
        return std::to_string(value);
    }
};

struct MenuCommitEvent {
    StrId row_id;
    i32 old_value = 0;
    i32 new_value = 0;
};

struct SelectToEditController {
    std::vector<MenuOptionRow> rows;
    usize cursor = 0;
    MenuEditMode mode = MenuEditMode::Browse;
    Opt<usize> editing_row;

    [[nodiscard]] bool is_editing() const noexcept { return mode == MenuEditMode::Editing; }

    [[nodiscard]] bool is_editing_row(usize index) const noexcept {
        return mode == MenuEditMode::Editing && editing_row.has_value() && *editing_row == index;
    }

    bool move_vertical(i32 delta) noexcept {
        if (mode != MenuEditMode::Browse || rows.empty() || delta == 0) return false;
        const i64 n = static_cast<i64>(rows.size());
        i64 next = (static_cast<i64>(cursor) + delta) % n;
        if (next < 0) next += n;
        cursor = static_cast<usize>(next);
        return true;
    }

    // Strictly NO-OP while browsing (zero value mutation). Adjusts draft_value only while Editing.
    bool adjust_horizontal(i32 delta) noexcept {
        if (mode != MenuEditMode::Editing || !editing_row.has_value() || *editing_row >= rows.size() || delta == 0) {
            return false;
        }
        MenuOptionRow& row = rows[*editing_row];
        if (row.max_value < row.min_value) return false;
        const i64 stride = std::max(row.step, 1);
        const i64 next = static_cast<i64>(row.draft_value) + delta * stride;
        if (row.wrap) {
            const i64 span = static_cast<i64>(row.max_value) - row.min_value + 1;
            i64 offset = (next - row.min_value) % span;
            if (offset < 0) offset += span;
            row.draft_value = static_cast<i32>(row.min_value + offset);
        } else {
            row.draft_value = static_cast<i32>(std::clamp<i64>(next, row.min_value, row.max_value));
        }
        return true;
    }

    // In Browse: enters Editing on current editable row and activates its edit indicator.
    // In Editing: commits draft_value -> value, clears indicator, exits to Browse, returns commit event.
    Opt<MenuCommitEvent> confirm() noexcept {
        if (rows.empty() || cursor >= rows.size()) return std::nullopt;
        if (mode == MenuEditMode::Browse) {
            MenuOptionRow& row = rows[cursor];
            if (!row.editable) return std::nullopt;
            row.draft_value = row.value;
            row.active_edit_indicator = true;
            editing_row = cursor;
            mode = MenuEditMode::Editing;
            return std::nullopt;
        }

        const usize idx = editing_row.value_or(cursor);
        MenuOptionRow& row = rows[idx];
        const i32 old_val = row.value;
        row.value = row.draft_value;
        row.active_edit_indicator = false;
        editing_row = std::nullopt;
        mode = MenuEditMode::Browse;
        return MenuCommitEvent{row.id, old_val, row.value};
    }

    // In Editing: discards draft_value (reverts to committed value), clears indicator, exits to Browse.
    // In Browse: returns false so caller can pop/close the overlay.
    bool cancel() noexcept {
        if (mode != MenuEditMode::Editing) return false;
        if (editing_row.has_value() && *editing_row < rows.size()) {
            MenuOptionRow& row = rows[*editing_row];
            row.draft_value = row.value;
            row.active_edit_indicator = false;
        }
        editing_row = std::nullopt;
        mode = MenuEditMode::Browse;
        return true;
    }
};

} // namespace engine::core
