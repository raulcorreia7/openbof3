#include <engine/client/mod_menu.hpp>

#include "mod_menu_internal.hpp"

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

EditSpec MakeEditSpec(const LuauOption& option) noexcept {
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

void FillEditRow(const ModOptions& options, const ModMenuRow& row, MenuOptionRow& out) {
    out.id = core::StrID{StrView{row.id}};
    out.label = row.label;
    out.value = row.value;
    out.draft_value = row.draft_value;
    out.editable = row.editable;
    out.active_edit_indicator = row.editing;
    if (row.option_index == kNoOption || row.option_index >= options.Rows().size()) return;
    const EditSpec spec = MakeEditSpec(options.Rows()[row.option_index].option);
    out.min_value = spec.minimum;
    out.max_value = spec.maximum;
    out.step = spec.step;
    out.wrap = spec.wrap;
}

} // namespace

usize ModMenuSystem::EditingIndex(const PageModel& model) const noexcept {
    if (!m_edit.IsEditing() || m_editing_key.empty()) return kNoOption;
    for (usize index = 0; index < model.rows.size(); ++index) {
        if (model.rows[index].id == m_editing_key && model.rows[index].editable) return index;
    }
    return kNoOption;
}

void ModMenuSystem::SyncEdit(const ModOptions& options, const PageModel& model) {
    core::MenuEditSystem next;
    std::vector<Str> keys;
    next.rows.reserve(model.rows.size());
    keys.reserve(model.rows.size());

    const usize active = EditingIndex(model);
    for (const ModMenuRow& model_row : model.rows) {
        MenuOptionRow row;
        FillEditRow(options, model_row, row);
        next.rows.push_back(std::move(row));
        keys.push_back(model_row.id);
    }

    if (active != kNoOption) {
        next.mode = MenuEditMode::Editing;
        next.editing_row = active;
        next.cursor = active;
    } else {
        m_editing_key.clear();
        next.mode = MenuEditMode::Browse;
        next.cursor = model.rows.empty() ? 0u : model.cursor;
    }

    m_edit = std::move(next);
    m_edit_keys = std::move(keys);
    if (!m_edit_keys.empty()) SetSelectionForDepth(model.depth, m_edit_keys[m_edit.cursor]);
}

ModMenuSystem::PageModel ModMenuSystem::Prepare(const ModOptions& options) {
    PageModel model = BuildModel(options);
    if (m_frames.size() > model.depth) m_frames.resize(model.depth);
    SyncEdit(options, model);
    return BuildModel(options);
}

ModMenuPage ModMenuSystem::Page(const ModOptions& options) const {
    auto copy = PageView(options);
    copy.revision = 0;
    return copy;
}

ModMenuPage ModMenuSystem::BuildPage(const ModOptions& options) const {
    const PageModel model = BuildModel(options);
    ModMenuPage out;
    out.title = model.title;
    out.editing = m_edit.IsEditing();
    out.can_back = model.depth > 0u;
    out.total_rows = model.rows.size();
    out.page_count = model.rows.empty() ? 0u : (model.rows.size() + m_page_size - 1u) / m_page_size;
    if (model.rows.empty()) return out;

    out.cursor = model.cursor;
    const usize start = (out.cursor / m_page_size) * m_page_size;
    out.page_index = start / m_page_size;
    const usize end = std::min(start + m_page_size, model.rows.size());
    out.rows.reserve(end - start);
    for (usize index = start; index < end; ++index) out.rows.push_back(model.rows[index]);
    return out;
}

const ModMenuPage& ModMenuSystem::PageView(const ModOptions& options) const {
    const auto rows = options.Rows();
    const OptionsWatch current{&options, rows.data(), rows.size(), options.Revision()};
    if (m_page_valid && m_watch == current) return m_page_cache;
    m_page_cache = BuildPage(options);
    m_page_cache.revision = ++m_page_revision;
    m_watch = current;
    m_page_valid = true;
    return m_page_cache;
}

Opt<ModMenuRow> ModMenuSystem::Selected(const ModOptions& options) const {
    const PageModel model = BuildModel(options);
    if (model.rows.empty()) return std::nullopt;
    return model.rows[model.cursor];
}

} // namespace client
