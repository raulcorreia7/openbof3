#include <engine/core/menu_edit.hpp>

#include <algorithm>
#include <string>

namespace core {

Str MenuOptionRow::FormatValueDisplay() const {
    if (active_edit_indicator) {
        return "[EDIT] < " + std::to_string(draft_value) + " >";
    }
    return std::to_string(value);
}

bool MenuEditSystem::MoveVertical(i32 delta) noexcept {
    if (mode != MenuEditMode::Browse || rows.empty() || delta == 0) return false;
    const i64 n = static_cast<i64>(rows.size());
    i64 next = (static_cast<i64>(cursor) + delta) % n;
    if (next < 0) next += n;
    cursor = static_cast<usize>(next);
    return true;
}

bool MenuEditSystem::AdjustHorizontal(i32 delta) noexcept {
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

Opt<MenuCommitEvent> MenuEditSystem::Confirm() noexcept {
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

bool MenuEditSystem::Cancel() noexcept {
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

} // namespace core
