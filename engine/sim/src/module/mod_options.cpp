#include <engine/sim/luau_host.hpp>
#include <engine/sim/mod_options.hpp>

#include <ankerl/unordered_dense.h>
#include <limits>
#include <utility>

namespace engine::sim {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

namespace {

using PackIds = ankerl::unordered_dense::map<Str, usize>;
using RestoredMap = ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, i32>>;

bool valid_value(const LuauOption& option, i32 value) {
    switch (option.kind) {
    case LuauOptionKind::Toggle:
        return value == 0 || value == 1;
    case LuauOptionKind::Choice:
        return !option.choices.empty() && value >= 1 && std::cmp_less_equal(value, option.choices.size());
    case LuauOptionKind::Integer:
    case LuauOptionKind::Slider: {
        if (option.step <= 0 || value < option.minimum || value > option.maximum) return false;
        const i64 offset = i64{value} - i64{option.minimum};
        return offset % i64{option.step} == 0;
    }
    default:
        return false;
    }
}

LuauError option_error(const ModOptionRow& row, StrView message) {
    return LuauError{Str("Mod option ") + row.mod_id + "." + row.option.id + ": " + Str(message)};
}

Expected<void, LuauError> validate_toggle_schema(const ModOptionRow& row) {
    const LuauOption& option = row.option;
    if (option.minimum != 0 || option.maximum != 1) {
        return std::unexpected(option_error(row, "toggle range must be 0..1"));
    }
    if (!valid_value(option, option.initial)) {
        return std::unexpected(option_error(row, "toggle default must be 0 or 1"));
    }
    return {};
}

Expected<void, LuauError> validate_choice_schema(const ModOptionRow& row) {
    const LuauOption& option = row.option;
    if (option.choices.empty()) return std::unexpected(option_error(row, "choice list must not be empty"));
    if (option.choices.size() > static_cast<usize>(std::numeric_limits<i32>::max())) {
        return std::unexpected(option_error(row, "too many choices"));
    }
    if (option.minimum != 1 || std::cmp_not_equal(option.maximum, option.choices.size()) || option.step != 1) {
        return std::unexpected(option_error(row, "choice range or step is invalid"));
    }
    ankerl::unordered_dense::set<Str> seen;
    for (const Str& choice : option.choices) {
        if (choice.empty()) return std::unexpected(option_error(row, "choice text must not be empty"));
        if (!seen.insert(choice).second) return std::unexpected(option_error(row, "duplicate choice text"));
    }
    if (!valid_value(option, option.initial)) {
        return std::unexpected(option_error(row, "choice default is out of range"));
    }
    return {};
}

Expected<void, LuauError> validate_numeric_schema(const ModOptionRow& row) {
    const LuauOption& option = row.option;
    if (option.step <= 0) return std::unexpected(option_error(row, "step must be positive"));
    if (option.minimum > option.maximum) return std::unexpected(option_error(row, "minimum exceeds maximum"));
    if (!valid_value(option, option.initial)) {
        return std::unexpected(option_error(row, "default is out of range or off step"));
    }
    return {};
}

Expected<void, LuauError> validate_schema(const ModOptionRow& row) {
    if (row.option.id.empty()) return std::unexpected(LuauError{"Mod option has empty id"});

    switch (row.option.kind) {
    case LuauOptionKind::Toggle:
        return validate_toggle_schema(row);
    case LuauOptionKind::Choice:
        return validate_choice_schema(row);
    case LuauOptionKind::Integer:
    case LuauOptionKind::Slider:
        return validate_numeric_schema(row);
    case LuauOptionKind::Action:
    case LuauOptionKind::Submenu:
    case LuauOptionKind::Section:
        return {};
    }
    return {};
}

Expected<void, LuauError> validate_pack_ids(Span<const Str> pack_ids) {
    ankerl::unordered_dense::set<Str> seen_packs;
    for (const Str& pack_id : pack_ids) {
        if (!seen_packs.insert(pack_id).second) {
            return std::unexpected(LuauError{Str("Duplicate pack id: ") + pack_id});
        }
    }
    return {};
}

Expected<void, LuauError> collect_restored(Span<const ModSetting> restored, RestoredMap& values) {
    for (const ModSetting& setting : restored) {
        if (!values[setting.mod_id].emplace(setting.id, setting.value).second) {
            return std::unexpected(
                LuauError{Str("Duplicate restored setting for ") + setting.mod_id + "." + setting.id});
        }
    }
    return {};
}

i32 resolved_value(const RestoredMap& restored, const ModOptionRow& row) {
    const auto mod = restored.find(row.mod_id);
    if (mod == restored.end()) return row.option.initial;

    const auto option = mod->second.find(row.option.id);
    if (option == mod->second.end() || !valid_value(row.option, option->second)) {
        return row.option.initial;
    }
    return option->second;
}

Expected<void, LuauError> activate_editable(LuauHost& host, MutSpan<ModOptionRow> rows, const RestoredMap& restored) {
    for (ModOptionRow& row : rows) {
        if (!row.option.editable()) continue;

        const i32 target = resolved_value(restored, row);
        auto activated = host.activate_option(row.mod_id, row.option.id, target);
        if (!activated) {
            return std::unexpected(LuauError{Str("Mod option ") + row.mod_id + "." + row.option.id +
                                             " activation failed: " + activated.error().message});
        }
        row.value = target;
    }
    return {};
}

} // namespace

Expected<ModOptions, LuauError> ModOptions::build(LuauHost& host, Span<const Str> pack_ids,
                                                  Span<const ModSetting> restored) {
    if (auto unique = validate_pack_ids(pack_ids); !unique) return std::unexpected(std::move(unique.error()));

    RestoredMap restored_values;
    if (auto collected = collect_restored(restored, restored_values); !collected) {
        return std::unexpected(std::move(collected.error()));
    }

    ModOptions out;
    out.host_ = &host;
    for (const Str& pack_id : pack_ids) {
        if (auto added = out.append_pack(host, pack_id); !added) {
            return std::unexpected(std::move(added.error()));
        }
    }
    if (auto ordered = out.sort_order(); !ordered) return std::unexpected(std::move(ordered.error()));
    if (auto activated = activate_editable(host, out.rows_, restored_values); !activated) {
        return std::unexpected(std::move(activated.error()));
    }

    out.visible_.assign(out.rows_.size(), 0);
    out.recompute_visibility();
    return out;
}

Expected<void, LuauError> ModOptions::append_pack(LuauHost& host, StrView pack_id) {
    const usize base = rows_.size();
    PackIds ids;
    std::vector<LuauOption> options = host.options(pack_id);

    for (LuauOption& option : options) {
        if (option.id.empty()) {
            return std::unexpected(LuauError{Str("Mod pack ") + Str(pack_id) + " has an option with empty id"});
        }
        const usize index = rows_.size();
        if (!ids.emplace(option.id, index).second) {
            return std::unexpected(LuauError{Str("Duplicate option id in ") + Str(pack_id) + ": " + option.id});
        }
        const i32 initial = option.initial;
        rows_.push_back(ModOptionRow{Str(pack_id), std::move(option), initial});
        links_.push_back(Link{});
    }

    for (usize index = base; index < rows_.size(); ++index) {
        const ModOptionRow& row = rows_[index];
        if (auto schema = validate_schema(row); !schema) return std::unexpected(std::move(schema.error()));

        Link& link = links_[index];
        if (!row.option.parent.empty()) {
            const auto parent = ids.find(row.option.parent);
            if (parent == ids.end()) return std::unexpected(option_error(row, "unknown parent page"));
            if (!rows_[parent->second].option.page()) {
                return std::unexpected(option_error(row, "parent is not a page"));
            }
            if (parent->second == index) return std::unexpected(option_error(row, "option is its own parent"));
            link.parent = parent->second;
        }

        if (row.option.visible_when.empty()) continue;
        const auto source = ids.find(row.option.visible_when);
        if (source == ids.end()) return std::unexpected(option_error(row, "unknown visible_when source"));
        const LuauOption& source_option = rows_[source->second].option;
        if (!source_option.editable()) {
            return std::unexpected(option_error(row, "visible_when source is not editable"));
        }
        if (source->second == index) {
            return std::unexpected(option_error(row, "option depends on its own visibility"));
        }
        if (!valid_value(source_option, row.option.equals)) {
            return std::unexpected(option_error(row, "visible_when equals is invalid for source"));
        }
        link.visible_source = source->second;
    }
    return {};
}

Expected<void, LuauError> ModOptions::sort_order() {
    std::vector<std::vector<usize>> children(rows_.size());
    std::vector<usize> indegree(rows_.size(), 0);
    for (usize index = 0; index < rows_.size(); ++index) {
        const Link& link = links_[index];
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
    for (usize index = 0; index < rows_.size(); ++index) {
        if (indegree[index] == 0) ready.push_back(index);
    }
    order_.reserve(rows_.size());
    while (!ready.empty()) {
        const usize node = ready.back();
        ready.pop_back();
        order_.push_back(node);
        for (const usize child : children[node]) {
            if (--indegree[child] == 0) ready.push_back(child);
        }
    }
    if (order_.size() != rows_.size()) {
        return std::unexpected(LuauError{"Mod option hierarchy cycle detected"});
    }
    return {};
}

ModOptions::ModOptions(ModOptions&& other) noexcept
    : host_(std::exchange(other.host_, nullptr)), revision_(other.revision_), rows_(std::move(other.rows_)),
      links_(std::move(other.links_)), visible_(std::move(other.visible_)), order_(std::move(other.order_)) {}

ModOptions& ModOptions::operator=(ModOptions&& other) noexcept {
    if (this == &other) return *this;
    host_ = std::exchange(other.host_, nullptr);
    revision_ = other.revision_;
    rows_ = std::move(other.rows_);
    links_ = std::move(other.links_);
    visible_ = std::move(other.visible_);
    order_ = std::move(other.order_);
    return *this;
}

bool ModOptions::visible(usize index) const noexcept {
    return index < visible_.size() && visible_[index] != 0;
}

void ModOptions::recompute_visibility() noexcept {
    for (const usize index : order_) {
        const Link& link = links_[index];
        const ModOptionRow& row = rows_[index];

        bool shown = link.parent == kNone || visible_[link.parent] != 0;
        if (shown && link.visible_source != kNone) {
            shown = visible_[link.visible_source] != 0 && rows_[link.visible_source].value == row.option.equals;
        }
        visible_[index] = static_cast<u8>(shown);
    }
}

Expected<Str, LuauError> ModOptions::change(usize index, i32 value) {
    if (host_ == nullptr) return std::unexpected(LuauError{"ModOptions is detached from its Luau host"});
    if (index >= rows_.size()) return std::unexpected(LuauError{"Unknown mod option index"});

    ModOptionRow& row = rows_[index];
    if (row.option.page()) {
        return std::unexpected(
            LuauError{Str("Mod option ") + row.mod_id + "." + row.option.id + " is a page, not a control"});
    }
    if (row.option.kind != LuauOptionKind::Action && !valid_value(row.option, value)) {
        return std::unexpected(LuauError{Str("Invalid value for mod option ") + row.mod_id + "." + row.option.id});
    }

    auto result = host_->activate_option(row.mod_id, row.option.id, value);
    if (!result) return result;

    if (row.option.editable()) {
        if (row.value != value) ++revision_;
        row.value = value;
        recompute_visibility();
    }
    return result;
}

void ModOptions::merge_settings(std::vector<ModSetting>& settings) const {
    using IdIndex = ankerl::unordered_dense::map<Str, usize>;
    ankerl::unordered_dense::map<Str, IdIndex> index;
    index.reserve(settings.size() + rows_.size());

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

    for (const ModOptionRow& row : rows_) {
        if (!row.option.editable()) continue;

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

} // namespace engine::sim
