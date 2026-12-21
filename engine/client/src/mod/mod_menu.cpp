#include <engine/client/mod_menu.hpp>

#include "mod_menu/internal.hpp"

#include <utility>

namespace engine::client {

using namespace engine::types;
using detail::kNoOption;
using engine::core::MenuCommitEvent;
using engine::core::MenuEditMode;
using engine::core::MenuOptionRow;
using engine::sim::LuauOption;
using engine::sim::LuauOptionKind;
using engine::sim::ModOptionRow;
using engine::sim::ModOptions;

ModMenuResult ModMenuController::move_vertical(const ModOptions& options, i32 delta) {
    ModMenuResult out;
    out.editing = edit_.is_editing();
    if (delta == 0) return out;

    const usize frames_before = frames_.size();
    const PageModel model = prepare(options);
    const bool synced_frames = frames_.size() != frames_before;
    if (model.rows.empty() || edit_.is_editing()) {
        if (synced_frames) invalidate_page();
        return out;
    }

    const usize before = edit_.cursor;
    if (!edit_.move_vertical(delta)) {
        if (synced_frames) invalidate_page();
        return out;
    }
    set_selection_for_depth(model.depth, edit_keys_[edit_.cursor]);
    out.changed = edit_.cursor != before;
    out.editing = edit_.is_editing();
    if (out.changed || synced_frames) invalidate_page();
    return out;
}

ModMenuResult ModMenuController::adjust_horizontal(ModOptions& options, i32 delta) {
    ModMenuResult out;
    out.editing = edit_.is_editing();
    if (delta == 0) return out;

    const usize frames_before = frames_.size();
    const PageModel model = prepare(options);
    const bool synced_frames = frames_.size() != frames_before;
    if (model.rows.empty() || !edit_.is_editing() || !edit_.editing_row.has_value()) {
        if (synced_frames) invalidate_page();
        return out;
    }
    if (*edit_.editing_row >= edit_.rows.size()) {
        if (synced_frames) invalidate_page();
        return out;
    }

    const usize row = *edit_.editing_row;
    const i32 before = edit_.rows[row].draft_value;
    if (!edit_.adjust_horizontal(delta)) {
        if (synced_frames) invalidate_page();
        return out;
    }

    out.changed = edit_.rows[row].draft_value != before;
    out.editing = true;
    if (out.changed || synced_frames) invalidate_page();
    return out;
}

usize ModMenuController::find_option_index(const PageModel& model, StrView key) noexcept {
    for (const ModMenuRow& row : model.rows) {
        if (row.id == key) return row.option_index;
    }
    return kNoOption;
}

ModMenuResult ModMenuController::commit_edit(ModOptions& options, const PageModel& model) {
    ModMenuResult out;
    const Str key = editing_key_;
    const Opt<MenuCommitEvent> event = edit_.confirm();
    editing_key_.clear();
    out.editing = false;
    invalidate_page();
    if (!event.has_value()) return out;
    if (event->new_value == event->old_value) return out;

    const usize option_index = find_option_index(model, key);
    if (option_index == kNoOption) return out;

    auto result = options.change(option_index, event->new_value);
    if (!result) {
        out.error = std::move(result.error());
        return out;
    }
    out.message = std::move(result.value());
    out.changed = true;
    out.committed = true;
    return out;
}

ModMenuResult ModMenuController::invoke_action(ModOptions& options, usize option_index) {
    ModMenuResult out;
    auto result = options.change(option_index, 0);
    if (!result) {
        out.error = std::move(result.error());
        return out;
    }
    out.message = std::move(result.value());
    out.changed = true;
    out.invoked = true;
    return out;
}

ModMenuResult ModMenuController::activate_row(ModOptions& options, const PageModel& model, const ModMenuRow& row) {
    ModMenuResult out;
    if (row.option_index == kNoOption) {
        frames_.push_back(PageFrame{row.mod_id, {}, {}});
        clear_edit_state();
        out.changed = true;
        out.page_changed = true;
        invalidate_page();
        return out;
    }

    const ModOptionRow& option = options.rows()[row.option_index];
    if (option.option.page()) {
        frames_.push_back(PageFrame{option.mod_id, option.option.id, {}});
        clear_edit_state();
        out.changed = true;
        out.page_changed = true;
        invalidate_page();
        return out;
    }
    if (option.option.kind == LuauOptionKind::Action) return invoke_action(options, row.option_index);
    if (!option.option.editable()) return out;

    (void)edit_.confirm();
    editing_key_ = row.id;
    set_selection_for_depth(model.depth, row.id);
    out.changed = true;
    out.editing = true;
    out.entered_edit = true;
    invalidate_page();
    return out;
}

ModMenuResult ModMenuController::confirm(ModOptions& options) {
    const PageModel model = prepare(options);
    ModMenuResult out;
    out.editing = edit_.is_editing();
    if (edit_.is_editing()) return commit_edit(options, model);
    if (model.rows.empty() || edit_.cursor >= model.rows.size()) return out;
    return activate_row(options, model, model.rows[edit_.cursor]);
}

ModMenuResult ModMenuController::back(const ModOptions& options) {
    ModMenuResult out;
    if (edit_.is_editing()) {
        (void)edit_.cancel();
        editing_key_.clear();
        out.changed = true;
        out.editing = false;
        invalidate_page();
        return out;
    }

    const PageModel model = build_model(options);
    const usize frames_before = frames_.size();
    if (frames_.size() > model.depth) frames_.resize(model.depth);
    if (!frames_.empty()) {
        frames_.pop_back();
        clear_edit_state();
        out.changed = true;
        out.page_changed = true;
        invalidate_page();
        return out;
    }
    if (frames_.size() != frames_before) invalidate_page();
    out.close_requested = true;
    return out;
}

} // namespace engine::client
