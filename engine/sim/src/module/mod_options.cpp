#include <engine/sim/luau_host.hpp>
#include <engine/sim/mod_options.hpp>

#include "mod_options_validation.hpp"

#include <utility>

namespace sim {

using namespace core;
using namespace mod_options_detail;
using core::Str;
using core::StrView;

namespace {

using PackIds = ankerl::unordered_dense::map<Str, usize>;

} // namespace

Expected<ModOptions, LuauError> ModOptions::Build(LuauHost& host, Span<const Str> pack_ids,
                                                  Span<const ModSetting> restored) {
    if (auto unique = ValidatePackIds(pack_ids); !unique) return std::unexpected(std::move(unique.error()));

    RestoredMap restored_values;
    if (auto collected = CollectRestored(restored, restored_values); !collected) {
        return std::unexpected(std::move(collected.error()));
    }

    ModOptions out;
    out.m_host = &host;
    for (const Str& pack_id : pack_ids) {
        if (auto added = out.AppendPack(host, pack_id); !added) {
            return std::unexpected(std::move(added.error()));
        }
    }
    if (auto ordered = out.SortOrder(); !ordered) return std::unexpected(std::move(ordered.error()));
    if (auto activated = ActivateEditable(host, out.m_rows, restored_values); !activated) {
        return std::unexpected(std::move(activated.error()));
    }

    out.m_visible.assign(out.m_rows.size(), 0);
    out.RecomputeVisibility();
    return out;
}

Expected<void, LuauError> ModOptions::AppendPack(LuauHost& host, StrView pack_id) {
    const usize base = m_rows.size();
    PackIds ids;
    std::vector<LuauOption> options = host.Options(pack_id);

    for (LuauOption& option : options) {
        if (option.id.empty()) {
            return std::unexpected(LuauError{Str("Mod pack ") + Str(pack_id) + " has an option with empty id"});
        }
        const usize index = m_rows.size();
        if (!ids.emplace(option.id, index).second) {
            return std::unexpected(LuauError{Str("Duplicate option id in ") + Str(pack_id) + ": " + option.id});
        }
        const i32 initial = option.initial;
        m_rows.push_back(ModOptionRow{Str(pack_id), std::move(option), initial});
        m_links.push_back(Link{});
    }

    for (usize index = base; index < m_rows.size(); ++index) {
        const ModOptionRow& row = m_rows[index];
        if (auto schema = ValidateOptionSchema(row); !schema) return std::unexpected(std::move(schema.error()));

        Link& link = m_links[index];
        if (!row.option.parent.empty()) {
            const auto parent = ids.find(row.option.parent);
            if (parent == ids.end()) return std::unexpected(OptionError(row, "unknown parent page"));
            if (!m_rows[parent->second].option.Page()) {
                return std::unexpected(OptionError(row, "parent is not a page"));
            }
            if (parent->second == index) return std::unexpected(OptionError(row, "option is its own parent"));
            link.parent = parent->second;
        }

        if (row.option.visible_when.empty()) continue;
        const auto source = ids.find(row.option.visible_when);
        if (source == ids.end()) return std::unexpected(OptionError(row, "unknown visible_when source"));
        const LuauOption& source_option = m_rows[source->second].option;
        if (!source_option.Editable()) {
            return std::unexpected(OptionError(row, "visible_when source is not editable"));
        }
        if (source->second == index) {
            return std::unexpected(OptionError(row, "option depends on its own visibility"));
        }
        if (!ValidOptionValue(source_option, row.option.equals)) {
            return std::unexpected(OptionError(row, "visible_when equals is invalid for source"));
        }
        link.visible_source = source->second;
    }
    return {};
}

Expected<void, LuauError> ModOptions::SortOrder() {
    std::vector<std::vector<usize>> children(m_rows.size());
    std::vector<usize> indegree(m_rows.size(), 0);
    for (usize index = 0; index < m_rows.size(); ++index) {
        const Link& link = m_links[index];
        if (link.parent != kNone) {
            children[link.parent].push_back(index);
            ++indegree[index];
        }
        if (link.visible_source != kNone) {
            children[link.visible_source].push_back(index);
            ++indegree[index];
        }
    }

    std::vector<usize> ready;
    for (usize index = 0; index < m_rows.size(); ++index) {
        if (indegree[index] == 0) ready.push_back(index);
    }
    m_order.reserve(m_rows.size());
    while (!ready.empty()) {
        const usize node = ready.back();
        ready.pop_back();
        m_order.push_back(node);
        for (const usize child : children[node]) {
            if (--indegree[child] == 0) ready.push_back(child);
        }
    }
    if (m_order.size() != m_rows.size()) {
        return std::unexpected(LuauError{"Mod option hierarchy cycle detected"});
    }
    return {};
}

ModOptions::ModOptions(ModOptions&& other) noexcept
    : m_host(std::exchange(other.m_host, nullptr)), m_revision(other.m_revision), m_rows(std::move(other.m_rows)),
      m_links(std::move(other.m_links)), m_visible(std::move(other.m_visible)), m_order(std::move(other.m_order)) {}

ModOptions& ModOptions::operator=(ModOptions&& other) noexcept {
    if (this == &other) return *this;
    m_host = std::exchange(other.m_host, nullptr);
    m_revision = other.m_revision;
    m_rows = std::move(other.m_rows);
    m_links = std::move(other.m_links);
    m_visible = std::move(other.m_visible);
    m_order = std::move(other.m_order);
    return *this;
}

bool ModOptions::Visible(usize index) const noexcept {
    return index < m_visible.size() && m_visible[index] != 0;
}

void ModOptions::RecomputeVisibility() noexcept {
    for (const usize index : m_order) {
        const Link& link = m_links[index];
        const ModOptionRow& row = m_rows[index];

        bool shown = link.parent == kNone || m_visible[link.parent] != 0;
        if (shown && link.visible_source != kNone) {
            shown = m_visible[link.visible_source] != 0 && m_rows[link.visible_source].value == row.option.equals;
        }
        m_visible[index] = static_cast<u8>(shown);
    }
}

Expected<Str, LuauError> ModOptions::Change(usize index, i32 value) {
    if (m_host == nullptr) return std::unexpected(LuauError{"ModOptions is detached from its Luau host"});
    if (index >= m_rows.size()) return std::unexpected(LuauError{"Unknown mod option index"});

    ModOptionRow& row = m_rows[index];
    if (row.option.Page()) {
        return std::unexpected(
            LuauError{Str("Mod option ") + row.mod_id + "." + row.option.id + " is a page, not a control"});
    }
    if (row.option.kind != LuauOptionKind::Action && !ValidOptionValue(row.option, value)) {
        return std::unexpected(LuauError{Str("Invalid value for mod option ") + row.mod_id + "." + row.option.id});
    }

    auto result = m_host->ActivateOption(row.mod_id, row.option.id, value);
    if (!result) return result;

    if (row.option.Editable()) {
        if (row.value != value) ++m_revision;
        row.value = value;
        RecomputeVisibility();
    }
    return result;
}

void ModOptions::MergeSettings(std::vector<ModSetting>& settings) const {
    using IdIndex = ankerl::unordered_dense::map<Str, usize>;
    ankerl::unordered_dense::map<Str, IdIndex> index;
    index.reserve(settings.size() + m_rows.size());

    usize kept = 0;
    for (usize i = 0; i < settings.size(); ++i) {
        auto& ids = index[settings[i].mod_id];
        const auto [it, inserted] = ids.emplace(settings[i].id, kept);
        if (!inserted) {
            settings[it->second].value = settings[i].value;
            continue;
        }
        if (kept != i) settings[kept] = std::move(settings[i]);
        ++kept;
    }
    settings.resize(kept);

    for (const ModOptionRow& row : m_rows) {
        if (!row.option.Editable()) continue;

        const auto mod_it = index.find(row.mod_id);
        if (mod_it == index.end()) {
            const usize position = settings.size();
            settings.push_back(ModSetting{row.mod_id, row.option.id, row.value});
            index[row.mod_id].emplace(row.option.id, position);
            continue;
        }

        const auto id_it = mod_it->second.find(row.option.id);
        if (id_it == mod_it->second.end()) {
            const usize position = settings.size();
            settings.push_back(ModSetting{row.mod_id, row.option.id, row.value});
            mod_it->second.emplace(row.option.id, position);
            continue;
        }
        settings[id_it->second].value = row.value;
    }
}

} // namespace sim
