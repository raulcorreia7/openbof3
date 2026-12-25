#include <engine/client/mod_menu.hpp>

#include "mod_menu_internal.hpp"

#include <utility>

namespace client {

using namespace core;
using core::MenuCommitEvent;
using detail::kNoOption;
using sim::LuauOptionKind;
using sim::ModOptionRow;
using sim::ModOptions;

ModMenuResult ModMenuSystem::MoveVertical(const ModOptions& options, i32 delta) {
    ModMenuResult out;
    out.editing = m_edit.IsEditing();
    if (delta == 0) return out;

    const usize frames_before = m_frames.size();
    const PageModel model = Prepare(options);
    const bool synced_frames = m_frames.size() != frames_before;
    if (model.rows.empty() || m_edit.IsEditing()) {
        if (synced_frames) InvalidatePage();
        return out;
    }

    const usize before = m_edit.cursor;
    if (!m_edit.MoveVertical(delta)) {
        if (synced_frames) InvalidatePage();
        return out;
    }
    SetSelectionForDepth(model.depth, m_edit_keys[m_edit.cursor]);
    out.changed = m_edit.cursor != before;
    out.editing = m_edit.IsEditing();
    if (out.changed || synced_frames) InvalidatePage();
    return out;
}

ModMenuResult ModMenuSystem::AdjustHorizontal(ModOptions& options, i32 delta) {
    ModMenuResult out;
    out.editing = m_edit.IsEditing();
    if (delta == 0) return out;

    const usize frames_before = m_frames.size();
    const PageModel model = Prepare(options);
    const bool synced_frames = m_frames.size() != frames_before;
    if (model.rows.empty() || !m_edit.IsEditing() || !m_edit.editing_row.has_value()) {
        if (synced_frames) InvalidatePage();
        return out;
    }
    if (*m_edit.editing_row >= m_edit.rows.size()) {
        if (synced_frames) InvalidatePage();
        return out;
    }

    const usize row = *m_edit.editing_row;
    const i32 before = m_edit.rows[row].draft_value;
    if (!m_edit.AdjustHorizontal(delta)) {
        if (synced_frames) InvalidatePage();
        return out;
    }

    out.changed = m_edit.rows[row].draft_value != before;
    out.editing = true;
    if (out.changed || synced_frames) InvalidatePage();
    return out;
}

usize ModMenuSystem::FindOptionIndex(const PageModel& model, StrView key) noexcept {
    for (const ModMenuRow& row : model.rows) {
        if (row.id == key) return row.option_index;
    }
    return kNoOption;
}

ModMenuResult ModMenuSystem::CommitEdit(ModOptions& options, const PageModel& model) {
    ModMenuResult out;
    const Str key = m_editing_key;
    const Opt<MenuCommitEvent> event = m_edit.Confirm();
    m_editing_key.clear();
    out.editing = false;
    InvalidatePage();
    if (!event.has_value()) return out;
    if (event->new_value == event->old_value) return out;

    const usize option_index = FindOptionIndex(model, key);
    if (option_index == kNoOption) return out;

    auto result = options.Change(option_index, event->new_value);
    if (!result) {
        out.error = std::move(result.error());
        return out;
    }
    out.message = std::move(result.value());
    out.changed = true;
    out.committed = true;
    return out;
}

ModMenuResult ModMenuSystem::InvokeAction(ModOptions& options, usize option_index) {
    ModMenuResult out;
    auto result = options.Change(option_index, 0);
    if (!result) {
        out.error = std::move(result.error());
        return out;
    }
    out.message = std::move(result.value());
    out.changed = true;
    out.invoked = true;
    return out;
}

ModMenuResult ModMenuSystem::ActivateRow(ModOptions& options, const PageModel& model, const ModMenuRow& row) {
    ModMenuResult out;
    if (row.option_index == kNoOption) {
        m_frames.push_back(PageFrame{row.mod_id, {}, {}});
        ClearEditState();
        out.changed = true;
        out.page_changed = true;
        InvalidatePage();
        return out;
    }

    const ModOptionRow& option = options.Rows()[row.option_index];
    if (option.option.Page()) {
        m_frames.push_back(PageFrame{option.mod_id, option.option.id, {}});
        ClearEditState();
        out.changed = true;
        out.page_changed = true;
        InvalidatePage();
        return out;
    }
    if (option.option.kind == LuauOptionKind::Action) return InvokeAction(options, row.option_index);
    if (!option.option.Editable()) return out;

    (void)m_edit.Confirm();
    m_editing_key = row.id;
    SetSelectionForDepth(model.depth, row.id);
    out.changed = true;
    out.editing = true;
    out.entered_edit = true;
    InvalidatePage();
    return out;
}

ModMenuResult ModMenuSystem::Confirm(ModOptions& options) {
    const PageModel model = Prepare(options);
    ModMenuResult out;
    out.editing = m_edit.IsEditing();
    if (m_edit.IsEditing()) return CommitEdit(options, model);
    if (model.rows.empty() || m_edit.cursor >= model.rows.size()) return out;
    return ActivateRow(options, model, model.rows[m_edit.cursor]);
}

ModMenuResult ModMenuSystem::back(const ModOptions& options) {
    ModMenuResult out;
    if (m_edit.IsEditing()) {
        (void)m_edit.Cancel();
        m_editing_key.clear();
        out.changed = true;
        out.editing = false;
        InvalidatePage();
        return out;
    }

    const PageModel model = BuildModel(options);
    const usize frames_before = m_frames.size();
    if (m_frames.size() > model.depth) m_frames.resize(model.depth);
    if (!m_frames.empty()) {
        m_frames.pop_back();
        ClearEditState();
        out.changed = true;
        out.page_changed = true;
        InvalidatePage();
        return out;
    }
    if (m_frames.size() != frames_before) InvalidatePage();
    out.close_requested = true;
    return out;
}

} // namespace client
