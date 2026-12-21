#include <engine/client/mod_menu.hpp>

#include <algorithm>
#include <string>
#include <utility>

namespace engine::client {

using namespace engine::types;
using engine::core::MenuCommitEvent;
using engine::core::MenuEditMode;
using engine::core::MenuOptionRow;
using engine::sim::LuauOption;
using engine::sim::LuauOptionKind;
using engine::sim::ModOptionRow;
using engine::sim::ModOptions;

namespace {

constexpr usize kNoOption = ~usize{0};

struct EditSpec {
    i32 minimum = 0;
    i32 maximum = 0;
    i32 step = 1;
    bool wrap = false;
};

EditSpec edit_spec(const LuauOption& option) noexcept {
    EditSpec spec;
    switch (option.kind) {
    case LuauOptionKind::Toggle:
        spec.maximum = 1;
        break;
    case LuauOptionKind::Choice:
        spec.minimum = 1;
        spec.maximum = static_cast<i32>(option.choices.size());
        spec.wrap = true;
        break;
    case LuauOptionKind::Integer:
    case LuauOptionKind::Slider: {
        spec.minimum = option.minimum;
        spec.step = std::max(option.step, 1);
        const i64 span = static_cast<i64>(option.maximum) - static_cast<i64>(option.minimum);
        const i64 aligned = span < 0 ? 0 : (span / spec.step) * spec.step;
        spec.maximum = static_cast<i32>(static_cast<i64>(option.minimum) + aligned);
        break;
    }
    case LuauOptionKind::Action:
    case LuauOptionKind::Submenu:
    case LuauOptionKind::Section:
        break;
    }
    return spec;
}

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

void fill_edit_row(const ModOptions& options, const ModMenuRow& row, MenuOptionRow& out) {
    out.id = engine::core::StrId{StrView{row.id}};
    out.label = row.label;
    out.value = row.value;
    out.draft_value = row.draft_value;
    out.editable = row.editable;
    out.active_edit_indicator = row.editing;
    if (row.option_index == kNoOption || row.option_index >= options.rows().size()) return;
    const EditSpec spec = edit_spec(options.rows()[row.option_index].option);
    out.min_value = spec.minimum;
    out.max_value = spec.maximum;
    out.step = spec.step;
    out.wrap = spec.wrap;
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

usize ModMenuController::editing_index(const PageModel& model) const noexcept {
    if (!edit_.is_editing() || editing_key_.empty()) return kNoOption;
    for (usize index = 0; index < model.rows.size(); ++index) {
        if (model.rows[index].id == editing_key_ && model.rows[index].editable) return index;
    }
    return kNoOption;
}

void ModMenuController::sync_edit(const ModOptions& options, const PageModel& model) {
    engine::core::SelectToEditController next;
    std::vector<Str> keys;
    next.rows.reserve(model.rows.size());
    keys.reserve(model.rows.size());

    const usize active = editing_index(model);
    for (const ModMenuRow& model_row : model.rows) {
        MenuOptionRow row;
        fill_edit_row(options, model_row, row);
        next.rows.push_back(std::move(row));
        keys.push_back(model_row.id);
    }

    if (active != kNoOption) {
        next.mode = MenuEditMode::Editing;
        next.editing_row = active;
        next.cursor = active;
    } else {
        editing_key_.clear();
        next.mode = MenuEditMode::Browse;
        next.cursor = model.rows.empty() ? 0u : model.cursor;
    }

    edit_ = std::move(next);
    edit_keys_ = std::move(keys);
    if (!edit_keys_.empty()) set_selection_for_depth(model.depth, edit_keys_[edit_.cursor]);
}

ModMenuController::PageModel ModMenuController::prepare(const ModOptions& options) {
    PageModel model = build_model(options);
    if (frames_.size() > model.depth) frames_.resize(model.depth);
    sync_edit(options, model);
    return build_model(options);
}

ModMenuPage ModMenuController::page(const ModOptions& options) const {
    auto copy = page_view(options);
    copy.revision = 0;
    return copy;
}

ModMenuPage ModMenuController::build_page(const ModOptions& options) const {
    const PageModel model = build_model(options);
    ModMenuPage out;
    out.title = model.title;
    out.editing = edit_.is_editing();
    out.can_back = model.depth > 0u;
    out.total_rows = model.rows.size();
    out.page_count = model.rows.empty() ? 0u : (model.rows.size() + page_size_ - 1u) / page_size_;
    if (model.rows.empty()) return out;

    out.cursor = model.cursor;
    const usize start = (out.cursor / page_size_) * page_size_;
    out.page_index = start / page_size_;
    const usize end = std::min(start + page_size_, model.rows.size());
    out.rows.reserve(end - start);
    for (usize index = start; index < end; ++index) out.rows.push_back(model.rows[index]);
    return out;
}

const ModMenuPage& ModMenuController::page_view(const ModOptions& options) const {
    const auto rows = options.rows();
    const OptionsWatch current{&options, rows.data(), rows.size(), options.revision()};
    if (page_valid_ && watch_ == current) return page_cache_;
    page_cache_ = build_page(options);
    page_cache_.revision = ++page_revision_;
    watch_ = current;
    page_valid_ = true;
    return page_cache_;
}

Opt<ModMenuRow> ModMenuController::selected(const ModOptions& options) const {
    const PageModel model = build_model(options);
    if (model.rows.empty()) return std::nullopt;
    return model.rows[model.cursor];
}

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
