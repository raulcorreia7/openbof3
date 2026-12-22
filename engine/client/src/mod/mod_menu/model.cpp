#include <engine/client/mod_menu.hpp>

#include "internal.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace client {

using namespace core;
using detail::kNoOption;
using sim::LuauOptionKind;
using sim::ModOptionRow;
using sim::ModOptions;

namespace {

Str format_value(const ModOptionRow& row, i32 value) {
    switch (row.option.kind) {
    case LuauOptionKind::Toggle:
        return value != 0 ? Str("On") : Str("Off");
    case LuauOptionKind::Choice:
        if (value >= 1 && static_cast<usize>(value) <= row.option.choices.size()) {
            return row.option.choices[static_cast<usize>(value - 1)];
        }
        return std::to_string(value);
    case LuauOptionKind::Integer:
    case LuauOptionKind::Slider:
        return std::to_string(value);
    case LuauOptionKind::Action:
    case LuauOptionKind::Submenu:
    case LuauOptionKind::Section:
        return {};
    }
    return {};
}

Str option_key(const ModOptionRow& row) {
    return row.mod_id + "." + row.option.id;
}

usize find_page_index(const ModOptions& options, StrView mod_id, StrView parent_id, StrView page_id) {
    const auto rows = options.rows();
    for (usize index = 0; index < rows.size(); ++index) {
        const ModOptionRow& row = rows[index];
        if (row.mod_id != mod_id || !row.option.page()) continue;
        if (row.option.id != page_id || row.option.parent != parent_id) continue;
        if (options.visible(index)) return index;
    }
    return kNoOption;
}

bool contains_mod(const std::vector<Str>& mods, StrView mod_id) {
    return std::ranges::find(mods, mod_id) != mods.end();
}

std::vector<Str> collect_mods(const ModOptions& options) {
    std::vector<Str> mods;
    for (const ModOptionRow& row : options.rows()) {
        if (!contains_mod(mods, row.mod_id)) mods.push_back(row.mod_id);
    }
    return mods;
}

ModMenuRow make_option_row(const ModOptionRow& row, usize index, i32 draft, bool editing) {
    ModMenuRow out;
    out.id = option_key(row);
    out.mod_id = row.mod_id;
    out.label = row.option.label;
    out.value = row.value;
    out.draft_value = draft;
    out.value_label = editing ? "< " + format_value(row, draft) + " >" : format_value(row, draft);
    out.kind = row.option.kind;
    out.option_index = index;
    out.editable = row.option.editable();
    out.page = row.option.page();
    out.editing = editing;
    return out;
}

} // namespace

ModMenuController::ModMenuController(usize page_size) noexcept : page_size_(page_size == 0u ? 1u : page_size) {}

void ModMenuController::set_page_size(usize rows) noexcept {
    const usize clamped = rows == 0u ? 1u : rows;
    if (clamped == page_size_) return;
    page_size_ = clamped;
    invalidate_page();
}

void ModMenuController::reset() noexcept {
    frames_.clear();
    root_selection_.clear();
    clear_edit_state();
    invalidate_page();
}

void ModMenuController::clear_edit_state() noexcept {
    edit_ = {};
    edit_keys_.clear();
    editing_key_.clear();
}

void ModMenuController::invalidate_page() noexcept {
    page_valid_ = false;
}

const Str& ModMenuController::selection_for_depth(usize depth) const noexcept {
    if (depth > 0u && depth <= frames_.size()) return frames_[depth - 1u].selected_row_id;
    return root_selection_;
}

void ModMenuController::set_selection_for_depth(usize depth, Str key) {
    if (depth > 0u && depth <= frames_.size()) {
        frames_[depth - 1u].selected_row_id = std::move(key);
    } else {
        root_selection_ = std::move(key);
    }
}

void ModMenuController::descend_frames(const ModOptions& options, PageLocation& location, usize start) const {
    for (usize index = start; index < frames_.size(); ++index) {
        const PageFrame& frame = frames_[index];
        if (frame.mod_id != location.mod_id || frame.page_id.empty()) break;
        const usize page_index = find_page_index(options, location.mod_id, location.page_id, frame.page_id);
        if (page_index == kNoOption) break;
        location.page_id = frame.page_id;
        location.title = options.rows()[page_index].option.label;
        ++location.depth;
    }
}

void ModMenuController::locate_multi_mod(const ModOptions& options, const std::vector<Str>& mods,
                                         PageLocation& location) const {
    if (frames_.empty() || !frames_.front().page_id.empty() || !contains_mod(mods, frames_.front().mod_id)) {
        location.synthetic_mods = true;
        return;
    }

    location.mod_id = frames_.front().mod_id;
    location.page_id.clear();
    location.title = frames_.front().mod_id;
    location.depth = 1u;
    descend_frames(options, location, 1u);
}

ModMenuController::PageLocation ModMenuController::locate_page(const ModOptions& options,
                                                               const std::vector<Str>& mods) const {
    PageLocation location;
    location.title = "Mods";
    if (mods.size() == 1u) {
        location.mod_id = mods.front();
        descend_frames(options, location, 0u);
    } else if (mods.size() > 1u) {
        locate_multi_mod(options, mods, location);
    }
    return location;
}

void ModMenuController::append_root_rows(const std::vector<Str>& mods, PageModel& model) {
    for (const Str& id : mods) {
        ModMenuRow row;
        row.id = id;
        row.mod_id = id;
        row.label = id;
        row.kind = LuauOptionKind::Submenu;
        row.option_index = kNoOption;
        row.page = true;
        model.rows.push_back(std::move(row));
    }
}

bool ModMenuController::editing_draft(const ModOptionRow& row, i32& draft) const {
    if (!edit_.is_editing() || editing_key_.empty() || editing_key_ != option_key(row)) return false;

    for (usize slot = 0; slot < edit_keys_.size() && slot < edit_.rows.size(); ++slot) {
        if (edit_keys_[slot] == editing_key_) {
            draft = edit_.rows[slot].draft_value;
            return true;
        }
    }
    return false;
}

void ModMenuController::append_option_rows(const ModOptions& options, const PageLocation& location,
                                           PageModel& model) const {
    const auto rows = options.rows();
    for (usize index = 0; index < rows.size(); ++index) {
        const ModOptionRow& row = rows[index];
        if (row.mod_id != location.mod_id || row.option.parent != location.page_id) continue;
        if (!options.visible(index)) continue;

        i32 draft = row.value;
        const bool editing = editing_draft(row, draft);
        model.rows.push_back(make_option_row(row, index, draft, editing));
    }
}

usize ModMenuController::resolve_cursor(const PageModel& model) const noexcept {
    if (edit_.is_editing() && !editing_key_.empty()) {
        for (usize index = 0; index < model.rows.size(); ++index) {
            if (model.rows[index].id == editing_key_) return index;
        }
    }

    const Str& selected = selection_for_depth(model.depth);
    for (usize index = 0; index < model.rows.size(); ++index) {
        if (model.rows[index].id == selected) return index;
    }
    return kNoOption;
}

ModMenuController::PageModel ModMenuController::build_model(const ModOptions& options) const {
    const std::vector<Str> mods = collect_mods(options);
    const PageLocation location = locate_page(options, mods);

    PageModel model;
    model.title = location.title;
    model.depth = location.depth;
    if (location.synthetic_mods) {
        append_root_rows(mods, model);
    } else if (!location.mod_id.empty()) {
        append_option_rows(options, location, model);
    }

    if (!model.rows.empty()) {
        const usize cursor = resolve_cursor(model);
        model.cursor = cursor == kNoOption ? 0u : cursor;
        model.rows[model.cursor].selected = true;
    }
    return model;
}

} // namespace client
