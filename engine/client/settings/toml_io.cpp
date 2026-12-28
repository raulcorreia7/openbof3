#include <engine/client/settings/registry.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <sstream>
#include <toml++/toml.hpp>
#include <utility>
#include <vector>

namespace client::settings {
namespace internal {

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
    if (val == nullptr || !WriteSettingBool(spec, out, val->get())) {
        return SetIoError(out_error, std::format(R"(expected boolean for "{}")", spec.id));
    }
    return true;
}

[[nodiscard]] bool ApplyChoiceNode(const SettingSpec& spec, const toml::node& node, ClientSettings& out,
                                   Str* out_error) {
    if (const auto* raw = node.as_integer()) {
        const i64 num = static_cast<i64>(raw->get());
        if (const Opt<i32> matched = MatchChoiceValue(spec, num)) {
            return WriteSettingInt(spec, out, *matched)
                       ? true
                       : SetIoError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
        }
        if (spec.has_hard_int_bounds) {
            const i32 clamped = core::ClampTo<i32>(num, spec.hard_int_min, spec.hard_int_max);
            return WriteSettingInt(spec, out, clamped)
                       ? true
                       : SetIoError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
        }
        return SetIoError(out_error, std::format(R"(invalid choice integer {} for "{}")", num, spec.id));
    }
    if (const auto* text = node.as_string()) {
        if (const Opt<i32> matched = MatchChoiceToken(spec, text->get())) {
            return WriteSettingInt(spec, out, *matched)
                       ? true
                       : SetIoError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
        }
        return SetIoError(out_error, std::format(R"(invalid choice "{}" for "{}")", text->get(), spec.id));
    }
    return SetIoError(out_error, std::format(R"(expected choice string or integer for "{}")", spec.id));
}

[[nodiscard]] bool ApplyIntRangeNode(const SettingSpec& spec, const toml::node& node, ClientSettings& out,
                                     Str* out_error) {
    const auto* val = node.as_integer();
    if (val == nullptr || !WriteSettingInt(spec, out, NormalizeSettingInt(spec, static_cast<i64>(val->get())))) {
        return SetIoError(out_error, std::format(R"(expected integer for "{}")", spec.id));
    }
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
    if (!raw || !std::isfinite(*raw)) {
        return SetIoError(out_error, std::format(R"(expected finite number for "{}")", spec.id));
    }
    const f32 clamped = std::clamp(static_cast<f32>(*raw), spec.float_min, spec.float_max);
    if (!WriteSettingFloat(spec, out, clamped)) {
        return SetIoError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
    }
    return true;
}

[[nodiscard]] bool ApplyStringNode(const SettingSpec& spec, const toml::node& node, ClientSettings& out,
                                   Str* out_error) {
    const auto* val = node.as_string();
    if (val == nullptr || !WriteSettingString(spec, out, val->get())) {
        return SetIoError(out_error, std::format(R"(expected string for "{}")", spec.id));
    }
    return true;
}

[[nodiscard]] bool ApplyStringListNode(const SettingSpec& spec, const toml::node& node, ClientSettings& out,
                                       Str* out_error) {
    const auto* arr = node.as_array();
    if (arr == nullptr) {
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
    if (!WriteSettingStringList(spec, out, std::move(items))) {
        return SetIoError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
    }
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

[[nodiscard]] Opt<UnknownTomlValue> ExtractUnknownArray(const toml::array& arr) {
    if (arr.empty()) return UnknownTomlValue{std::vector<Str>{}};
    if (arr[0].is_string()) {
        std::vector<Str> items;
        items.reserve(arr.size());
        for (const toml::node& elem : arr) {
            const auto* s = elem.as_string();
            if (s == nullptr) return std::nullopt;
            items.emplace_back(s->get());
        }
        return UnknownTomlValue{std::move(items)};
    }
    if (arr[0].is_integer()) {
        std::vector<i64> items;
        items.reserve(arr.size());
        for (const toml::node& elem : arr) {
            const auto* v = elem.as_integer();
            if (v == nullptr) return std::nullopt;
            items.push_back(static_cast<i64>(v->get()));
        }
        return UnknownTomlValue{std::move(items)};
    }
    if (arr[0].is_floating_point()) {
        std::vector<f64> items;
        items.reserve(arr.size());
        for (const toml::node& elem : arr) {
            const auto* v = elem.as_floating_point();
            if (v == nullptr) return std::nullopt;
            items.push_back(static_cast<f64>(v->get()));
        }
        return UnknownTomlValue{std::move(items)};
    }
    if (arr[0].is_boolean()) {
        std::vector<bool> items;
        items.reserve(arr.size());
        for (const toml::node& elem : arr) {
            const auto* v = elem.as_boolean();
            if (v == nullptr) return std::nullopt;
            items.push_back(v->get());
        }
        return UnknownTomlValue{std::move(items)};
    }
    return std::nullopt;
}

[[nodiscard]] Opt<UnknownTomlValue> ExtractUnknownNode(const toml::node& node) {
    if (const auto* b = node.as_boolean()) return UnknownTomlValue{b->get()};
    if (const auto* i = node.as_integer()) return UnknownTomlValue{static_cast<i64>(i->get())};
    if (const auto* f = node.as_floating_point()) return UnknownTomlValue{static_cast<f64>(f->get())};
    if (const auto* s = node.as_string()) return UnknownTomlValue{Str{s->get()}};
    if (const auto* a = node.as_array()) return ExtractUnknownArray(*a);
    return std::nullopt;
}

void PreserveUnknownEntry(ClientSettings& out, StrView section, StrView key, UnknownTomlValue value) {
    for (UnknownTomlEntry& entry : out.preserved_unknown_toml) {
        if (entry.section == section && entry.key == key) {
            entry.value = std::move(value);
            return;
        }
    }
    out.preserved_unknown_toml.push_back(UnknownTomlEntry{Str{section}, Str{key}, std::move(value)});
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
        if (section_prefix.empty() && (key == "schema_version" || key == "schema")) continue;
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
            if (Opt<UnknownTomlValue> preserved = ExtractUnknownNode(node)) {
                PreserveUnknownEntry(out, section_prefix, key, std::move(*preserved));
            }
            continue;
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
    const Opt<i32> raw = ReadSettingInt(spec, settings);
    if (!raw) return;
    i32 value = *raw;
    if (spec.int_normalizer == IntNormalizerKind::FrameLimit) {
        value = NormalizeSettingInt(spec, static_cast<i64>(value));
    }
    if (spec.has_hard_int_bounds) {
        value = core::ClampTo<i32>(static_cast<i64>(value), spec.hard_int_min, spec.hard_int_max);
    }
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
        if (const Opt<bool> val = ReadSettingBool(spec, settings)) target.insert_or_assign(key, *val);
        return;
    case SettingKind::Choice:
        WriteChoiceValue(target, spec, settings);
        return;
    case SettingKind::IntRange:
        if (const Opt<i32> val = ReadSettingInt(spec, settings)) {
            target.insert_or_assign(key, static_cast<i64>(NormalizeSettingInt(spec, static_cast<i64>(*val))));
        }
        return;
    case SettingKind::FloatRange:
        if (const Opt<f32> val = ReadSettingFloat(spec, settings)) {
            target.insert_or_assign(key, static_cast<f64>(std::clamp(*val, spec.float_min, spec.float_max)));
        }
        return;
    case SettingKind::String:
        if (const Opt<Str> val = ReadSettingString(spec, settings)) target.insert_or_assign(key, *val);
        return;
    case SettingKind::StringList:
        if (const Opt<std::vector<Str>> list = ReadSettingStringList(spec, settings)) {
            toml::array arr;
            for (const Str& item : *list) arr.push_back(item);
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
        for (const Str& slot : settings.gameplay.radial_slots) slots.push_back(slot);
        EnsureSubTable(root, "gameplay").insert_or_assign("radial_slots", std::move(slots));
    }
}

void WritePreservedUnknownValue(toml::table& target, StrView key, const UnknownTomlValue& value) {
    if (const auto* b = std::get_if<bool>(&value)) {
        target.insert_or_assign(key, *b);
    } else if (const auto* i = std::get_if<i64>(&value)) {
        target.insert_or_assign(key, *i);
    } else if (const auto* f = std::get_if<f64>(&value)) {
        target.insert_or_assign(key, *f);
    } else if (const auto* s = std::get_if<Str>(&value)) {
        target.insert_or_assign(key, *s);
    } else if (const auto* sv = std::get_if<std::vector<Str>>(&value)) {
        toml::array arr;
        for (const Str& item : *sv) arr.push_back(item);
        target.insert_or_assign(key, std::move(arr));
    } else if (const auto* iv = std::get_if<std::vector<i64>>(&value)) {
        toml::array arr;
        for (const i64 item : *iv) arr.push_back(item);
        target.insert_or_assign(key, std::move(arr));
    } else if (const auto* fv = std::get_if<std::vector<f64>>(&value)) {
        toml::array arr;
        for (const f64 item : *fv) arr.push_back(item);
        target.insert_or_assign(key, std::move(arr));
    } else if (const auto* bv = std::get_if<std::vector<bool>>(&value)) {
        toml::array arr;
        for (const bool item : *bv) arr.push_back(item);
        target.insert_or_assign(key, std::move(arr));
    }
}

void WritePreservedUnknowns(toml::table& root, const ClientSettings& settings, const ISettingsRegistry& registry) {
    for (const UnknownTomlEntry& entry : settings.preserved_unknown_toml) {
        if (entry.key.empty()) continue;
        if (FindSpecByPath(registry, entry.section, entry.key) != nullptr) continue;
        toml::table& target = entry.section.empty() ? root : EnsureSubTable(root, entry.section);
        WritePreservedUnknownValue(target, entry.key, entry.value);
    }
}

} // namespace internal

bool ParseSettingsToml(StrView toml_text, ClientSettings& out, Str* out_error) {
    return ParseSettingsToml(toml_text, DefaultSettingsRegistry(), out, out_error);
}

bool ParseSettingsToml(StrView toml_text, const ISettingsRegistry& registry, ClientSettings& out, Str* out_error) {
    toml::table root;
#if TOML_EXCEPTIONS
    try {
        root = toml::parse(toml_text);
    } catch (const toml::parse_error& err) {
        return internal::SetIoError(out_error, Str{err.description()});
    }
#else
    toml::parse_result parsed = toml::parse(toml_text);
    if (!parsed) {
        return internal::SetIoError(out_error, Str{parsed.error().description()});
    }
    root = std::move(parsed).table();
#endif
    if (!internal::ValidateSchemaVersion(root, out_error)) return false;

    ClientSettings candidate = out;
    if (!internal::ApplyTable(root, StrView{}, registry, candidate, out_error)) return false;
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
        if (spec != nullptr) internal::WriteSpecToToml(root, *spec, settings);
    }
    internal::WriteExtraArrays(root, settings);
    internal::WritePreservedUnknowns(root, settings, registry);
    std::ostringstream oss;
    oss << toml::toml_formatter{root};
    Str out = oss.str();
    if (!out.empty() && out.back() != '\n') out.push_back('\n');
    return out;
}

} // namespace client::settings
