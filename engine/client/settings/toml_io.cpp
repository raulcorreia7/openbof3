#include <engine/client/settings/registry.hpp>
#include <engine/core/toml/toml.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>
#include <vector>

namespace client::settings {
namespace internal {

namespace ct = core::toml;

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

[[nodiscard]] bool ApplyBoolNode(const SettingSpec& spec, const ct::Value& node, ClientSettings& out, Str* out_error) {
    const auto val = node.AsBool();
    if (!val || !WriteSettingBool(spec, out, *val)) {
        return SetIoError(out_error, std::format(R"(expected boolean for "{}")", spec.id));
    }
    return true;
}

[[nodiscard]] bool ApplyChoiceNode(const SettingSpec& spec, const ct::Value& node, ClientSettings& out,
                                   Str* out_error) {
    if (const auto raw = node.AsI64()) {
        const i64 num = *raw;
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
    if (const auto text = node.AsString()) {
        if (const Opt<i32> matched = MatchChoiceToken(spec, *text)) {
            return WriteSettingInt(spec, out, *matched)
                       ? true
                       : SetIoError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
        }
        return SetIoError(out_error, std::format(R"(invalid choice "{}" for "{}")", *text, spec.id));
    }
    return SetIoError(out_error, std::format(R"(expected choice string or integer for "{}")", spec.id));
}

[[nodiscard]] bool ApplyIntRangeNode(const SettingSpec& spec, const ct::Value& node, ClientSettings& out,
                                     Str* out_error) {
    const auto val = node.AsI64();
    if (!val || !WriteSettingInt(spec, out, NormalizeSettingInt(spec, *val))) {
        return SetIoError(out_error, std::format(R"(expected integer for "{}")", spec.id));
    }
    return true;
}

[[nodiscard]] bool ApplyFloatRangeNode(const SettingSpec& spec, const ct::Value& node, ClientSettings& out,
                                       Str* out_error) {
    const Opt<f64> raw = node.AsF64();
    if (!raw || !std::isfinite(*raw)) {
        return SetIoError(out_error, std::format(R"(expected finite number for "{}")", spec.id));
    }
    const f32 clamped = std::clamp(static_cast<f32>(*raw), spec.float_min, spec.float_max);
    if (!WriteSettingFloat(spec, out, clamped)) {
        return SetIoError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
    }
    return true;
}

[[nodiscard]] bool ApplyStringNode(const SettingSpec& spec, const ct::Value& node, ClientSettings& out,
                                   Str* out_error) {
    const auto val = node.AsString();
    if (!val || !WriteSettingString(spec, out, *val)) {
        return SetIoError(out_error, std::format(R"(expected string for "{}")", spec.id));
    }
    return true;
}

[[nodiscard]] bool ApplyStringListNode(const SettingSpec& spec, const ct::Value& node, ClientSettings& out,
                                       Str* out_error) {
    const auto* arr = node.AsArray();
    if (arr == nullptr) {
        return SetIoError(out_error, std::format(R"(expected string array for "{}")", spec.id));
    }
    std::vector<Str> items;
    items.reserve(arr->size());
    for (const ct::Value& item : *arr) {
        const auto text = item.AsString();
        if (!text) {
            return SetIoError(out_error, std::format(R"(expected string element in "{}")", spec.id));
        }
        items.emplace_back(*text);
    }
    if (!WriteSettingStringList(spec, out, std::move(items))) {
        return SetIoError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
    }
    return true;
}

[[nodiscard]] bool ApplySpecNode(const SettingSpec& spec, const ct::Value& node, ClientSettings& out, Str* out_error) {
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

[[nodiscard]] bool ApplyGlowColorsNode(const ct::Value& node, ClientSettings& out, Str* out_error) {
    const auto* arr = node.AsArray();
    if (arr == nullptr || arr->size() > out.video.glow_colors.size()) {
        return SetIoError(out_error, Str{R"(expected array of up to 4 RGB integers for "video.glow_colors")"});
    }
    auto palette = VideoSettings{}.glow_colors;
    for (usize i = 0u; i < arr->size(); ++i) {
        const auto elem = (*arr)[i].AsI64();
        if (!elem) {
            return SetIoError(out_error, Str{R"(expected integer color entry in "video.glow_colors")"});
        }
        palette[i] = core::ClampTo<i32>(*elem, i64{0}, static_cast<i64>(kMaxRgb24));
    }
    out.video.glow_colors = palette;
    return true;
}

[[nodiscard]] bool ApplyRadialSlotsNode(const ct::Value& node, ClientSettings& out, Str* out_error) {
    const auto* arr = node.AsArray();
    if (arr == nullptr || arr->size() > out.gameplay.radial_slots.size()) {
        return SetIoError(out_error, Str{R"(expected array of up to 6 strings for "gameplay.radial_slots")"});
    }
    auto slots = GameplaySettings{}.radial_slots;
    for (usize i = 0u; i < arr->size(); ++i) {
        const auto elem = (*arr)[i].AsString();
        if (!elem) {
            return SetIoError(out_error, Str{R"(expected string entry in "gameplay.radial_slots")"});
        }
        slots[i] = Str{*elem};
    }
    out.gameplay.radial_slots = std::move(slots);
    return true;
}

template <class T> [[nodiscard]] Opt<UnknownTomlValue> ExtractTypedArray(const ct::Array& arr) {
    std::vector<T> items;
    items.reserve(arr.size());
    for (const ct::Value& elem : arr) {
        const auto* ptr = std::get_if<T>(&elem.data);
        if (ptr == nullptr) return std::nullopt;
        items.push_back(*ptr);
    }
    return UnknownTomlValue{std::move(items)};
}

[[nodiscard]] Opt<UnknownTomlValue> ExtractUnknownArray(const ct::Array& arr) {
    if (arr.empty()) return UnknownTomlValue{std::vector<Str>{}};
    if (arr[0].IsString()) return ExtractTypedArray<Str>(arr);
    if (arr[0].IsI64()) return ExtractTypedArray<i64>(arr);
    if (arr[0].IsF64()) return ExtractTypedArray<f64>(arr);
    if (arr[0].IsBool()) return ExtractTypedArray<bool>(arr);
    return std::nullopt;
}

[[nodiscard]] Opt<UnknownTomlValue> ExtractUnknownNode(const ct::Value& node) {
    if (node.IsBool()) return UnknownTomlValue{*node.AsBool()};
    if (node.IsI64()) return UnknownTomlValue{*node.AsI64()};
    if (node.IsF64()) return UnknownTomlValue{*node.AsF64()};
    if (node.IsString()) return UnknownTomlValue{Str{*node.AsString()}};
    if (const auto* a = node.AsArray()) return ExtractUnknownArray(*a);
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

[[nodiscard]] bool ValidateSchemaVersion(const ct::Table& root, Str* out_error) {
    for (const StrView meta_key : {StrView{"schema_version"}, StrView{"schema"}}) {
        const ct::Value* node = root.find(meta_key);
        if (node == nullptr) continue;
        const auto ver = node->AsI64();
        if (!ver || *ver != static_cast<i64>(kSettingsSchemaVersion)) {
            return SetIoError(
                out_error, std::format(R"(unsupported settings schema version (expected {}))", kSettingsSchemaVersion));
        }
    }
    return true;
}

[[nodiscard]] bool ApplyTable(const ct::Table& table, StrView section_prefix, const ISettingsRegistry& registry,
                              ClientSettings& out, Str* out_error) {
    for (const auto& [key, node] : table.entries) {
        if (section_prefix.empty() && (key == "schema_version" || key == "schema")) continue;
        const Str path = DottedPath(section_prefix, key);
        if (const auto* child = node.AsTable()) {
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

void WriteChoiceValue(ct::Table& section, const SettingSpec& spec, const ClientSettings& settings) {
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
        section.Set(key, ct::Value{static_cast<i64>(value)});
    } else {
        section.Set(key, ct::Value{Str{name}});
    }
}

void WriteSpecToToml(ct::Table& root, const SettingSpec& spec, const ClientSettings& settings) {
    const StrView sec_name = SettingConfigSection(spec);
    ct::Table& target = sec_name.empty() ? root : root.EnsureTable(sec_name);
    const StrView key = SettingConfigKey(spec);
    switch (spec.kind) {
    case SettingKind::Bool:
        if (const Opt<bool> val = ReadSettingBool(spec, settings)) target.Set(key, ct::Value{*val});
        return;
    case SettingKind::Choice:
        WriteChoiceValue(target, spec, settings);
        return;
    case SettingKind::IntRange:
        if (const Opt<i32> val = ReadSettingInt(spec, settings)) {
            target.Set(key, ct::Value{static_cast<i64>(NormalizeSettingInt(spec, static_cast<i64>(*val)))});
        }
        return;
    case SettingKind::FloatRange:
        if (const Opt<f32> val = ReadSettingFloat(spec, settings)) {
            target.Set(key, ct::Value{static_cast<f64>(std::clamp(*val, spec.float_min, spec.float_max))});
        }
        return;
    case SettingKind::String:
        if (const Opt<Str> val = ReadSettingString(spec, settings)) target.Set(key, ct::Value{*val});
        return;
    case SettingKind::StringList:
        if (const Opt<std::vector<Str>> list = ReadSettingStringList(spec, settings)) {
            ct::Array arr;
            arr.reserve(list->size());
            for (const Str& item : *list) arr.emplace_back(ct::Value{item});
            target.Set(key, ct::Value{std::move(arr)});
        }
        return;
    }
}

void WriteExtraArrays(ct::Table& root, const ClientSettings& settings) {
    const VideoSettings default_video{};
    if (settings.video.glow_colors != default_video.glow_colors) {
        ct::Array colors;
        usize active = settings.video.glow_colors.size();
        while (active > 0u && settings.video.glow_colors[active - 1u] < 0) --active;
        for (usize i = 0u; i < active; ++i) {
            const i32 clamped = core::ClampTo<i32>(static_cast<i64>(settings.video.glow_colors[i]), i64{0},
                                                   static_cast<i64>(kMaxRgb24));
            colors.emplace_back(ct::Value{static_cast<i64>(clamped)});
        }
        root.EnsureTable("video").Set("glow_colors", ct::Value{std::move(colors)});
    }
    const GameplaySettings default_gameplay{};
    if (settings.gameplay.radial_slots != default_gameplay.radial_slots) {
        ct::Array slots;
        slots.reserve(settings.gameplay.radial_slots.size());
        for (const Str& slot : settings.gameplay.radial_slots) slots.emplace_back(ct::Value{slot});
        root.EnsureTable("gameplay").Set("radial_slots", ct::Value{std::move(slots)});
    }
}

template <class T> ct::Array MakeTomlArray(const std::vector<T>& items) {
    ct::Array arr;
    arr.reserve(items.size());
    for (const T& item : items) arr.emplace_back(ct::Value{item});
    return arr;
}

void WritePreservedUnknownValue(ct::Table& target, StrView key, const UnknownTomlValue& value) {
    if (const auto* b = std::get_if<bool>(&value)) {
        target.Set(key, ct::Value{*b});
    } else if (const auto* i = std::get_if<i64>(&value)) {
        target.Set(key, ct::Value{*i});
    } else if (const auto* f = std::get_if<f64>(&value)) {
        target.Set(key, ct::Value{*f});
    } else if (const auto* s = std::get_if<Str>(&value)) {
        target.Set(key, ct::Value{*s});
    } else if (const auto* sv = std::get_if<std::vector<Str>>(&value)) {
        target.Set(key, ct::Value{MakeTomlArray(*sv)});
    } else if (const auto* iv = std::get_if<std::vector<i64>>(&value)) {
        target.Set(key, ct::Value{MakeTomlArray(*iv)});
    } else if (const auto* fv = std::get_if<std::vector<f64>>(&value)) {
        target.Set(key, ct::Value{MakeTomlArray(*fv)});
    } else if (const auto* bv = std::get_if<std::vector<bool>>(&value)) {
        target.Set(key, ct::Value{MakeTomlArray(*bv)});
    }
}

void WritePreservedUnknowns(ct::Table& root, const ClientSettings& settings, const ISettingsRegistry& registry) {
    for (const UnknownTomlEntry& entry : settings.preserved_unknown_toml) {
        if (entry.key.empty()) continue;
        if (FindSpecByPath(registry, entry.section, entry.key) != nullptr) continue;
        ct::Table& target = entry.section.empty() ? root : root.EnsureTable(entry.section);
        WritePreservedUnknownValue(target, entry.key, entry.value);
    }
}

} // namespace internal

bool ParseSettingsToml(StrView toml_text, ClientSettings& out, Str* out_error) {
    return ParseSettingsToml(toml_text, DefaultSettingsRegistry(), out, out_error);
}

bool ParseSettingsToml(StrView toml_text, const ISettingsRegistry& registry, ClientSettings& out, Str* out_error) {
    const auto parsed = core::toml::ParseText(toml_text);
    if (!parsed) {
        return internal::SetIoError(out_error, parsed.error());
    }
    if (!internal::ValidateSchemaVersion(*parsed, out_error)) return false;

    ClientSettings candidate = out;
    if (!internal::ApplyTable(*parsed, StrView{}, registry, candidate, out_error)) return false;
    out = std::move(candidate);
    return true;
}

Str SerializeSettingsToml(const ClientSettings& settings) {
    return SerializeSettingsToml(settings, DefaultSettingsRegistry());
}

Str SerializeSettingsToml(const ClientSettings& settings, const ISettingsRegistry& registry) {
    core::toml::Table root;
    root.Set("schema_version", core::toml::Value{static_cast<i64>(kSettingsSchemaVersion)});
    for (const SettingSpec* spec : registry.RegisteredSpecs()) {
        if (spec != nullptr) internal::WriteSpecToToml(root, *spec, settings);
    }
    internal::WriteExtraArrays(root, settings);
    internal::WritePreservedUnknowns(root, settings, registry);
    return core::toml::Serialize(root);
}

} // namespace client::settings
