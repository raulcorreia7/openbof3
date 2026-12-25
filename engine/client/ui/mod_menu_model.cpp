#include <engine/client/mod_menu.hpp>

#include "mod_menu_internal.hpp"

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

Str FormatValue(const ModOptionRow& row, i32 value) {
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

Str OptionKey(const ModOptionRow& row) {
    return row.mod_id + "." + row.option.id;
}

usize FindPageIndex(const ModOptions& options, StrView mod_id, StrView parent_id, StrView page_id) {
    const auto rows = options.Rows();
    for (usize index = 0; index < rows.size(); ++index) {
        const ModOptionRow& row = rows[index];
        if (row.mod_id != mod_id || !row.option.Page()) continue;
        if (row.option.id != page_id || row.option.parent != parent_id) continue;
        if (options.Visible(index)) return index;
    }
    return kNoOption;
}

bool ContainsMod(const std::vector<Str>& mods, StrView mod_id) {
    return std::ranges::find(mods, mod_id) != mods.end();
}

std::vector<Str> CollectMods(const ModOptions& options) {
    std::vector<Str> mods;
    for (const ModOptionRow& row : options.Rows()) {
        if (!ContainsMod(mods, row.mod_id)) mods.push_back(row.mod_id);
    }
    return mods;
}

ModMenuRow MakeOptionRow(const ModOptionRow& row, usize index, i32 draft, bool editing) {
    ModMenuRow out;
    out.id = OptionKey(row);
    out.mod_id = row.mod_id;
    out.label = row.option.label;
    out.value = row.value;
    out.draft_value = draft;
    out.value_label = editing ? "< " + FormatValue(row, draft) + " >" : FormatValue(row, draft);
    out.kind = row.option.kind;
    out.option_index = index;
    out.editable = row.option.Editable();
    out.page = row.option.Page();
    out.editing = editing;
    return out;
}

} // namespace

ModMenuSystem::ModMenuSystem(usize page_size) noexcept : m_page_size(page_size == 0u ? 1u : page_size) {}

void ModMenuSystem::SetPageSize(usize rows) noexcept {
    const usize clamped = rows == 0u ? 1u : rows;
    if (clamped == m_page_size) return;
    m_page_size = clamped;
    InvalidatePage();
}

void ModMenuSystem::Reset() noexcept {
    m_frames.clear();
    m_root_selection.clear();
    ClearEditState();
    InvalidatePage();
}

void ModMenuSystem::ClearEditState() noexcept {
    m_edit = {};
    m_edit_keys.clear();
    m_editing_key.clear();
}

void ModMenuSystem::InvalidatePage() noexcept {
    m_page_valid = false;
}

const Str& ModMenuSystem::SelectionForDepth(usize depth) const noexcept {
    if (depth > 0u && depth <= m_frames.size()) return m_frames[depth - 1u].selected_row_id;
    return m_root_selection;
}

void ModMenuSystem::SetSelectionForDepth(usize depth, Str key) {
    if (depth > 0u && depth <= m_frames.size()) {
        m_frames[depth - 1u].selected_row_id = std::move(key);
    } else {
        m_root_selection = std::move(key);
    }
}

void ModMenuSystem::DescendFrames(const ModOptions& options, PageLocation& location, usize start) const {
    for (usize index = start; index < m_frames.size(); ++index) {
        const PageFrame& frame = m_frames[index];
        if (frame.mod_id != location.mod_id || frame.page_id.empty()) break;
        const usize page_index = FindPageIndex(options, location.mod_id, location.page_id, frame.page_id);
        if (page_index == kNoOption) break;
        location.page_id = frame.page_id;
        location.title = options.Rows()[page_index].option.label;
        ++location.depth;
    }
}

void ModMenuSystem::LocateMultiMod(const ModOptions& options, const std::vector<Str>& mods,
                                   PageLocation& location) const {
    if (m_frames.empty() || !m_frames.front().page_id.empty() || !ContainsMod(mods, m_frames.front().mod_id)) {
        location.synthetic_mods = true;
        return;
    }

    location.mod_id = m_frames.front().mod_id;
    location.page_id.clear();
    location.title = m_frames.front().mod_id;
    location.depth = 1u;
    DescendFrames(options, location, 1u);
}

ModMenuSystem::PageLocation ModMenuSystem::LocatePage(const ModOptions& options, const std::vector<Str>& mods) const {
    PageLocation location;
    location.title = "Mods";
    if (mods.size() == 1u) {
        location.mod_id = mods.front();
        DescendFrames(options, location, 0u);
    } else if (mods.size() > 1u) {
        LocateMultiMod(options, mods, location);
    }
    return location;
}

void ModMenuSystem::AppendRootRows(const std::vector<Str>& mods, PageModel& model) {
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

bool ModMenuSystem::EditingDraft(const ModOptionRow& row, i32& draft) const {
    if (!m_edit.IsEditing() || m_editing_key.empty() || m_editing_key != OptionKey(row)) return false;

    for (usize slot = 0; slot < m_edit_keys.size() && slot < m_edit.rows.size(); ++slot) {
        if (m_edit_keys[slot] == m_editing_key) {
            draft = m_edit.rows[slot].draft_value;
            return true;
        }
    }
    return false;
}

void ModMenuSystem::AppendOptionRows(const ModOptions& options, const PageLocation& location, PageModel& model) const {
    const auto rows = options.Rows();
    for (usize index = 0; index < rows.size(); ++index) {
        const ModOptionRow& row = rows[index];
        if (row.mod_id != location.mod_id || row.option.parent != location.page_id) continue;
        if (!options.Visible(index)) continue;

        i32 draft = row.value;
        const bool editing = EditingDraft(row, draft);
        model.rows.push_back(MakeOptionRow(row, index, draft, editing));
    }
}

usize ModMenuSystem::ResolveCursor(const PageModel& model) const noexcept {
    if (m_edit.IsEditing() && !m_editing_key.empty()) {
        for (usize index = 0; index < model.rows.size(); ++index) {
            if (model.rows[index].id == m_editing_key) return index;
        }
    }

    const Str& selected = SelectionForDepth(model.depth);
    for (usize index = 0; index < model.rows.size(); ++index) {
        if (model.rows[index].id == selected) return index;
    }
    return kNoOption;
}

ModMenuSystem::PageModel ModMenuSystem::BuildModel(const ModOptions& options) const {
    const std::vector<Str> mods = CollectMods(options);
    const PageLocation location = LocatePage(options, mods);

    PageModel model;
    model.title = location.title;
    model.depth = location.depth;
    if (location.synthetic_mods) {
        AppendRootRows(mods, model);
    } else if (!location.mod_id.empty()) {
        AppendOptionRows(options, location, model);
    }

    if (!model.rows.empty()) {
        const usize cursor = ResolveCursor(model);
        model.cursor = cursor == kNoOption ? 0u : cursor;
        model.rows[model.cursor].selected = true;
    }
    return model;
}

} // namespace client
