#include <engine/client/mod_menu.hpp>

#include "internal.hpp"

#include <algorithm>
#include <utility>

namespace client {

using namespace core;
using core::MenuEditMode;
using core::MenuOptionRow;
using detail::kNoOption;
using sim::LuauOption;
using sim::LuauOptionKind;
using sim::ModOptions;

namespace {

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

void fill_edit_row(const ModOptions& options, const ModMenuRow& row, MenuOptionRow& out) {
    out.id = core::StrID{StrView{row.id}};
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

usize ModMenuController::editing_index(const PageModel& model) const noexcept {
    if (!edit_.is_editing() || editing_key_.empty()) return kNoOption;
    for (usize index = 0; index < model.rows.size(); ++index) {
        if (model.rows[index].id == editing_key_ && model.rows[index].editable) return index;
    }
    return kNoOption;
}

void ModMenuController::sync_edit(const ModOptions& options, const PageModel& model) {
    core::SelectToEditController next;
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

} // namespace client
