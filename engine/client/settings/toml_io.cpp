#include <engine/client/settings/registry.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <sstream>
#include <toml++/toml.hpp>
#include <utility>
#include <vector>

namespace client::settings {
namespace {

[[nodiscard]] bool SetIoError(Str* out_error, Str message) {
    if (out_error != nullptr) *out_error = std::move(message);
    return false;
}

[[nodiscard]] Str DottedPath(StrView section, StrView key) {
    if (section.empty()) return Str{key};
    Str out;
    out.reserve(section.size() + key.size() + 1u);
    out.append(section);
    out.push_back('.');
    out.append(key);
    return out;
}

[[nodiscard]] const SettingSpec* FindSpecByPath(const ISettingsRegistry& registry, StrView section,
                                                StrView key) noexcept {
    for (const SettingSpec* spec : registry.RegisteredSpecs()) {
        if (spec != nullptr && SettingConfigSection(*spec) == section && SettingConfigKey(*spec) == key) {
            return spec;
        }
    }
    return registry.Find(DottedPath(section, key));
}

[[nodiscard]] bool ApplyBoolNode(const SettingSpec& spec, const toml::node& node, ClientSettings& out, Str* out_error) {
    const auto* val = node.as_boolean();
    if (val == nullptr || spec.set_bool == nullptr) {
        return SetIoError(out_error, std::format(R"(expected boolean for "{}")", spec.id));
    }
    spec.set_bool(out, val->get());
    return true;
}

[[nodiscard]] bool ApplyChoiceNode(const SettingSpec& spec, const toml::node& node, ClientSettings& out,
                                   Str* out_error) {
    if (spec.set_int == nullptr) return SetIoError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
    if (const auto* raw = node.as_integer()) {
        const i64 num = static_cast<i64>(raw->get());
        if (const Opt<i32> matched = MatchChoiceValue(spec, num)) {
            spec.set_int(out, *matched);
            return true;
        }
        if (spec.has_hard_int_bounds) {
            spec.set_int(out, core::ClampTo<i32>(num, spec.hard_int_min, spec.hard_int_max));
            return true;
        }
        return SetIoError(out_error, std::format(R"(invalid choice integer {} for "{}")", num, spec.id));
    }
    if (const auto* text = node.as_string()) {
        if (const Opt<i32> matched = MatchChoiceToken(spec, text->get())) {
            spec.set_int(out, *matched);
            return true;
        }
        return SetIoError(out_error, std::format(R"(invalid choice "{}" for "{}")", text->get(), spec.id));
    }
    return SetIoError(out_error, std::format(R"(expected choice string or integer for "{}")", spec.id));
}

[[nodiscard]] bool ApplyIntRangeNode(const SettingSpec& spec, const toml::node& node, ClientSettings& out,
                                     Str* out_error) {
    const auto* val = node.as_integer();
    if (val == nullptr || spec.set_int == nullptr) {
        return SetIoError(out_error, std::format(R"(expected integer for "{}")", spec.id));
    }
    spec.set_int(out, NormalizeSettingInt(spec, static_cast<i64>(val->get())));
    return true;
}

[[nodiscard]] bool ApplyFloatRangeNode(const SettingSpec& spec, const toml::node& node, ClientSettings& out,
                                       Str* out_error) {
    Opt<f64> raw;
    if (const auto* real = node.as_floating_point()) {
        raw = static_cast<f64>(real->get());
    } else if (const auto* integer = node.as_integer()) {
        raw = static_cast<f64>(integer->get());
    }
    if (!raw || !std::isfinite(*raw) || spec.set_float == nullptr) {
        return SetIoError(out_error, std::format(R"(expected finite number for "{}")", spec.id));
    }
    spec.set_float(out, std::clamp(static_cast<f32>(*raw), spec.float_min, spec.float_max));
    return true;
}

[[nodiscard]] bool ApplyStringNode(const SettingSpec& spec, const toml::node& node, ClientSettings& out,
                                   Str* out_error) {
    const auto* val = node.as_string();
    if (val == nullptr || spec.set_string == nullptr) {
        return SetIoError(out_error, std::format(R"(expected string for "{}")", spec.id));
    }
    spec.set_string(out, val->get());
    return true;
}

[[nodiscard]] bool ApplyStringListNode(const SettingSpec& spec, const toml::node& node, ClientSettings& out,
                                       Str* out_error) {
    const auto* arr = node.as_array();
    if (arr == nullptr || spec.set_string_list == nullptr) {
        return SetIoError(out_error, std::format(R"(expected string array for "{}")", spec.id));
    }
    std::vector<Str> items;
    items.reserve(arr->size());
    for (const toml::node& item : *arr) {
        const auto* text = item.as_string();
        if (text == nullptr) {
            return SetIoError(out_error, std::format(R"(expected string element in "{}")", spec.id));
        }
        items.emplace_back(text->get());
    }
    spec.set_string_list(out, std::move(items));
    return true;
}

[[nodiscard]] bool ApplySpecNode(const SettingSpec& spec, const toml::node& node, ClientSettings& out, Str* out_error) {
    switch (spec.kind) {
    case SettingKind::Bool:
        return ApplyBoolNode(spec, node, out, out_error);
    case SettingKind::Choice:
        return ApplyChoiceNode(spec, node, out, out_error);
    case SettingKind::IntRange:
        return ApplyIntRangeNode(spec, node, out, out_error);
    case SettingKind::FloatRange:
        return ApplyFloatRangeNode(spec, node, out, out_error);
    case SettingKind::String:
        return ApplyStringNode(spec, node, out, out_error);
    case SettingKind::StringList:
        return ApplyStringListNode(spec, node, out, out_error);
    }
    return SetIoError(out_error, std::format(R"(unsupported setting kind for "{}")", spec.id));
}

[[nodiscard]] bool ApplyGlowColorsNode(const toml::node& node, ClientSettings& out, Str* out_error) {
    const auto* arr = node.as_array();
    if (arr == nullptr || arr->size() > out.video.glow_colors.size()) {
        return SetIoError(out_error, Str{R"(expected array of up to 4 RGB integers for "video.glow_colors")"});
    }
    auto palette = VideoSettings{}.glow_colors;
    for (usize i = 0u; i < arr->size(); ++i) {
        const auto* elem = (*arr)[i].as_integer();
        if (elem == nullptr) {
            return SetIoError(out_error, Str{R"(expected integer color entry in "video.glow_colors")"});
        }
        palette[i] = core::ClampTo<i32>(static_cast<i64>(elem->get()), i64{0}, static_cast<i64>(kMaxRgb24));
    }
    out.video.glow_colors = palette;
    return true;
}

[[nodiscard]] bool ApplyRadialSlotsNode(const toml::node& node, ClientSettings& out, Str* out_error) {
    const auto* arr = node.as_array();
    if (arr == nullptr || arr->size() > out.gameplay.radial_slots.size()) {
        return SetIoError(out_error, Str{R"(expected array of up to 6 strings for "gameplay.radial_slots")"});
    }
    auto slots = GameplaySettings{}.radial_slots;
    for (usize i = 0u; i < arr->size(); ++i) {
        const auto* elem = (*arr)[i].as_string();
        if (elem == nullptr) {
            return SetIoError(out_error, Str{R"(expected string entry in "gameplay.radial_slots")"});
        }
        slots[i] = elem->get();
    }
    out.gameplay.radial_slots = std::move(slots);
    return true;
}

[[nodiscard]] bool ValidateSchemaVersion(const toml::table& root, Str* out_error) {
    for (const StrView meta_key : {StrView{"schema_version"}, StrView{"schema"}}) {
        const toml::node* node = root.get(meta_key);
        if (node == nullptr) continue;
        const auto* ver = node->as_integer();
        if (ver == nullptr || static_cast<i64>(ver->get()) != static_cast<i64>(kSettingsSchemaVersion)) {
            return SetIoError(
                out_error, std::format(R"(unsupported settings schema version (expected {}))", kSettingsSchemaVersion));
        }
    }
    return true;
}

[[nodiscard]] bool ApplyTable(const toml::table& table, StrView section_prefix, const ISettingsRegistry& registry,
                              ClientSettings& out, Str* out_error) {
    for (const auto& [name, node] : table) {
        const StrView key = name.str();
        if (section_prefix.empty() && (key == "schema_version" || key == "schema")) {
            continue;
        }
        const Str path = DottedPath(section_prefix, key);
        if (const auto* child = node.as_table()) {
            if (!ApplyTable(*child, path, registry, out, out_error)) return false;
            continue;
        }
        if (IsRetiredSettingKey(key) || IsRetiredSettingKey(path)) {
            return SetIoError(out_error, std::format(R"(retired video setting "{}" is no longer supported)", path));
        }
        if (section_prefix == "video" && key == "glow_colors") {
            if (!ApplyGlowColorsNode(node, out, out_error)) return false;
            continue;
        }
        if (section_prefix == "gameplay" && key == "radial_slots") {
            if (!ApplyRadialSlotsNode(node, out, out_error)) return false;
            continue;
        }
        const SettingSpec* spec = FindSpecByPath(registry, section_prefix, key);
        if (spec == nullptr) {
            return SetIoError(out_error, std::format(R"(unknown setting "{}")", path));
        }
        if (!ApplySpecNode(*spec, node, out, out_error)) return false;
    }
    return true;
}

[[nodiscard]] toml::table& EnsureSubTable(toml::table& root, StrView dotted) {
    toml::table* current = &root;
    usize pos = 0u;
    while (pos <= dotted.size()) {
        const usize dot = dotted.find('.', pos);
        const StrView part = dotted.substr(pos, dot == StrView::npos ? StrView::npos : dot - pos);
        if (!(*current)[part].is_table()) {
            current->insert_or_assign(part, toml::table{});
        }
        current = (*current)[part].as_table();
        if (dot == StrView::npos) break;
        pos = dot + 1u;
    }
    return *current;
}

void WriteChoiceValue(toml::table& section, const SettingSpec& spec, const ClientSettings& settings) {
    i32 value = spec.get_int(settings);
    if (spec.normalize_int != nullptr) value = spec.normalize_int(static_cast<i64>(value));
    if (spec.has_hard_int_bounds)
        value = core::ClampTo<i32>(static_cast<i64>(value), spec.hard_int_min, spec.hard_int_max);
    const StrView key = SettingConfigKey(spec);
    const StrView name = ChoiceConfigName(spec, value);
    if (spec.config_as_int || name.empty()) {
        section.insert_or_assign(key, static_cast<i64>(value));
    } else {
        section.insert_or_assign(key, Str{name});
    }
}

void WriteSpecToToml(toml::table& root, const SettingSpec& spec, const ClientSettings& settings) {
    const StrView sec_name = SettingConfigSection(spec);
    toml::table& target = sec_name.empty() ? root : EnsureSubTable(root, sec_name);
    const StrView key = SettingConfigKey(spec);
    switch (spec.kind) {
    case SettingKind::Bool:
        if (spec.get_bool != nullptr) target.insert_or_assign(key, spec.get_bool(settings));
        return;
    case SettingKind::Choice:
        if (spec.get_int != nullptr) WriteChoiceValue(target, spec, settings);
        return;
    case SettingKind::IntRange:
        if (spec.get_int != nullptr) {
            const i32 clamped = NormalizeSettingInt(spec, static_cast<i64>(spec.get_int(settings)));
            target.insert_or_assign(key, static_cast<i64>(clamped));
        }
        return;
    case SettingKind::FloatRange:
        if (spec.get_float != nullptr) {
            const f32 clamped = std::clamp(spec.get_float(settings), spec.float_min, spec.float_max);
            target.insert_or_assign(key, static_cast<f64>(clamped));
        }
        return;
    case SettingKind::String:
        if (spec.get_string != nullptr) target.insert_or_assign(key, spec.get_string(settings));
        return;
    case SettingKind::StringList:
        if (spec.get_string_list != nullptr) {
            toml::array arr;
            for (const Str& item : spec.get_string_list(settings)) {
                arr.push_back(item);
            }
            target.insert_or_assign(key, std::move(arr));
        }
        return;
    }
}

void WriteExtraArrays(toml::table& root, const ClientSettings& settings) {
    const VideoSettings default_video{};
    if (settings.video.glow_colors != default_video.glow_colors) {
        toml::array colors;
        usize active = settings.video.glow_colors.size();
        while (active > 0u && settings.video.glow_colors[active - 1u] < 0) --active;
        for (usize i = 0u; i < active; ++i) {
            const i32 clamped = core::ClampTo<i32>(static_cast<i64>(settings.video.glow_colors[i]), i64{0},
                                                   static_cast<i64>(kMaxRgb24));
            colors.push_back(static_cast<i64>(clamped));
        }
        EnsureSubTable(root, "video").insert_or_assign("glow_colors", std::move(colors));
    }
    const GameplaySettings default_gameplay{};
    if (settings.gameplay.radial_slots != default_gameplay.radial_slots) {
        toml::array slots;
        for (const Str& slot : settings.gameplay.radial_slots) {
            slots.push_back(slot);
        }
        EnsureSubTable(root, "gameplay").insert_or_assign("radial_slots", std::move(slots));
    }
}

} // namespace

bool ParseSettingsToml(StrView toml_text, ClientSettings& out, Str* out_error) {
    return ParseSettingsToml(toml_text, DefaultSettingsRegistry(), out, out_error);
}

bool ParseSettingsToml(StrView toml_text, const ISettingsRegistry& registry, ClientSettings& out, Str* out_error) {
    toml::table root;
#if TOML_EXCEPTIONS
    try {
        root = toml::parse(toml_text);
    } catch (const toml::parse_error& err) {
        return SetIoError(out_error, Str{err.description()});
    }
#else
    toml::parse_result parsed = toml::parse(toml_text);
    if (!parsed) {
        return SetIoError(out_error, Str{parsed.error().description()});
    }
    root = std::move(parsed).table();
#endif
    if (!ValidateSchemaVersion(root, out_error)) return false;

    ClientSettings candidate = out;
    if (!ApplyTable(root, StrView{}, registry, candidate, out_error)) return false;
    out = std::move(candidate);
    return true;
}

Str SerializeSettingsToml(const ClientSettings& settings) {
    return SerializeSettingsToml(settings, DefaultSettingsRegistry());
}

Str SerializeSettingsToml(const ClientSettings& settings, const ISettingsRegistry& registry) {
    toml::table root;
    root.insert_or_assign("schema_version", static_cast<i64>(kSettingsSchemaVersion));
    for (const SettingSpec* spec : registry.RegisteredSpecs()) {
        if (spec != nullptr) WriteSpecToToml(root, *spec, settings);
    }
    WriteExtraArrays(root, settings);
    std::ostringstream oss;
    oss << toml::toml_formatter{root};
    Str out = oss.str();
    if (!out.empty() && out.back() != '\n') out.push_back('\n');
    return out;
}

} // namespace client::settings
