#include "mod_options_validation.hpp"

#include <engine/sim/luau_host.hpp>

#include <limits>
#include <utility>

namespace sim::mod_options_detail {

namespace {

Expected<void, LuauError> validate_toggle_schema(const ModOptionRow& row) {
    const LuauOption& option = row.option;
    if (option.minimum != 0 || option.maximum != 1) {
        return std::unexpected(option_error(row, "toggle range must be 0..1"));
    }
    if (!valid_option_value(option, option.initial)) {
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
    if (!valid_option_value(option, option.initial)) {
        return std::unexpected(option_error(row, "choice default is out of range"));
    }
    return {};
}

Expected<void, LuauError> validate_numeric_schema(const ModOptionRow& row) {
    const LuauOption& option = row.option;
    if (option.step <= 0) return std::unexpected(option_error(row, "step must be positive"));
    if (option.minimum > option.maximum) return std::unexpected(option_error(row, "minimum exceeds maximum"));
    if (!valid_option_value(option, option.initial)) {
        return std::unexpected(option_error(row, "default is out of range or off step"));
    }
    return {};
}

i32 resolved_value(const RestoredMap& restored, const ModOptionRow& row) {
    const auto mod = restored.find(row.mod_id);
    if (mod == restored.end()) return row.option.initial;

    const auto option = mod->second.find(row.option.id);
    if (option == mod->second.end() || !valid_option_value(row.option, option->second)) {
        return row.option.initial;
    }
    return option->second;
}

} // namespace

bool valid_option_value(const LuauOption& option, i32 value) {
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

Expected<void, LuauError> validate_option_schema(const ModOptionRow& row) {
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

} // namespace sim::mod_options_detail
