#include <engine/core/toml/toml.hpp>

#include "settings_internal.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace client::settings {
namespace {

namespace ct = core::toml;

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
        if (spec != nullptr && SettingConfigSection(*spec) == section && SettingConfigKey(*spec) == key) return spec;
    }
    return registry.Find(DottedPath(section, key));
}

[[nodiscard]] bool ReadOnlyIoError(const SettingSpec& spec, Str* out_error) {
    return internal::SetError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
}

[[nodiscard]] bool ApplySpecNode(const SettingSpec& spec, const ct::Value& node, ClientSettings& out, Str* out_error) {
    switch (spec.kind) {
    case SettingKind::Bool: {
        const auto val = node.AsBool();
        if (!val || !WriteSettingBool(spec, out, *val)) {
            return internal::SetError(out_error, std::format(R"(expected boolean for "{}")", spec.id));
        }
        return true;
    }
    case SettingKind::Choice:
        if (const auto raw = node.AsI64()) {
            if (const Opt<i32> matched = MatchChoiceValue(spec, *raw)) {
                return WriteSettingInt(spec, out, *matched) ? true : ReadOnlyIoError(spec, out_error);
            }
            if (spec.has_hard_int_bounds) {
                const i32 clamped = core::ClampTo<i32>(*raw, spec.hard_int_min, spec.hard_int_max);
                return WriteSettingInt(spec, out, clamped) ? true : ReadOnlyIoError(spec, out_error);
            }
            return internal::SetError(out_error, std::format(R"(invalid choice integer {} for "{}")", *raw, spec.id));
        }
        if (const auto text = node.AsString()) {
            if (const Opt<i32> matched = MatchChoiceToken(spec, *text)) {
                return WriteSettingInt(spec, out, *matched) ? true : ReadOnlyIoError(spec, out_error);
            }
            return internal::SetError(out_error, std::format(R"(invalid choice "{}" for "{}")", *text, spec.id));
        }
        return internal::SetError(out_error, std::format(R"(expected choice string or integer for "{}")", spec.id));
    case SettingKind::IntRange: {
        const auto val = node.AsI64();
        if (!val || !WriteSettingInt(spec, out, NormalizeSettingInt(spec, *val))) {
            return internal::SetError(out_error, std::format(R"(expected integer for "{}")", spec.id));
        }
        return true;
    }
    case SettingKind::FloatRange: {
        const Opt<f64> raw = node.AsF64();
        if (!raw || !std::isfinite(*raw)) {
            return internal::SetError(out_error, std::format(R"(expected finite number for "{}")", spec.id));
        }
        const f32 clamped = std::clamp(static_cast<f32>(*raw), spec.float_min, spec.float_max);
        return WriteSettingFloat(spec, out, clamped) ? true : ReadOnlyIoError(spec, out_error);
    }
    case SettingKind::String: {
        const auto val = node.AsString();
        if (!val || !WriteSettingString(spec, out, *val)) {
            return internal::SetError(out_error, std::format(R"(expected string for "{}")", spec.id));
        }
        return true;
    }
    case SettingKind::StringList: {
        const auto* arr = node.AsArray();
        if (arr == nullptr) {
            return internal::SetError(out_error, std::format(R"(expected string array for "{}")", spec.id));
        }
        std::vector<Str> items;
        items.reserve(arr->size());
        for (const ct::Value& item : *arr) {
            const auto text = item.AsString();
            if (!text) return internal::SetError(out_error, std::format(R"(expected string element in "{}")", spec.id));
            items.emplace_back(*text);
        }
        return WriteSettingStringList(spec, out, std::move(items)) ? true : ReadOnlyIoError(spec, out_error);
    }
    }
    return internal::SetError(out_error, std::format(R"(unsupported setting kind for "{}")", spec.id));
}

[[nodiscard]] bool ApplyGlowColorsNode(const ct::Value& node, ClientSettings& out, Str* out_error) {
    const auto* arr = node.AsArray();
    if (arr == nullptr || arr->size() > out.video.glow_colors.size()) {
        return internal::SetError(out_error, Str{R"(expected array of up to 4 RGB integers for "video.glow_colors")"});
    }
    auto palette = VideoSettings{}.glow_colors;
    for (usize i = 0u; i < arr->size(); ++i) {
        const auto elem = (*arr)[i].AsI64();
        if (!elem) {
            return internal::SetError(out_error, Str{R"(expected integer color entry in "video.glow_colors")"});
        }
        palette[i] = core::ClampTo<i32>(*elem, i64{0}, static_cast<i64>(kMaxRgb24));
    }
    out.video.glow_colors = palette;
    return true;
}

[[nodiscard]] bool ApplyRadialSlotsNode(const ct::Value& node, ClientSettings& out, Str* out_error) {
    const auto* arr = node.AsArray();
    if (arr == nullptr || arr->size() > out.gameplay.radial_slots.size()) {
        return internal::SetError(out_error, Str{R"(expected array of up to 6 strings for "gameplay.radial_slots")"});
    }
    auto slots = GameplaySettings{}.radial_slots;
    for (usize i = 0u; i < arr->size(); ++i) {
        const auto elem = (*arr)[i].AsString();
        if (!elem) return internal::SetError(out_error, Str{R"(expected string entry in "gameplay.radial_slots")"});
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

[[nodiscard]] Opt<UnknownTomlValue> ExtractUnknownNode(const ct::Value& node) {
    return std::visit(
        [](const auto& val) -> Opt<UnknownTomlValue> {
            using T = std::decay_t<decltype(val)>;
            if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, i64> || std::is_same_v<T, f64> ||
                          std::is_same_v<T, Str>) {
                return UnknownTomlValue{val};
            } else if constexpr (std::is_same_v<T, ct::Array>) {
                if (val.empty()) return UnknownTomlValue{std::vector<Str>{}};
                if (val[0].IsString()) return ExtractTypedArray<Str>(val);
                if (val[0].IsI64()) return ExtractTypedArray<i64>(val);
                if (val[0].IsF64()) return ExtractTypedArray<f64>(val);
                if (val[0].IsBool()) return ExtractTypedArray<bool>(val);
            }
            return std::nullopt;
        },
        node.data);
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
            return internal::SetError(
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
            return internal::SetError(out_error,
                                      std::format(R"(retired video setting "{}" is no longer supported)", path));
        }
        if (section_prefix == "video" && key == "glow_colors") {
            if (!ApplyGlowColorsNode(node, out, out_error)) return false;
            continue;
        }
        if (section_prefix == "gameplay" && key == "radial_slots") {
            if (!ApplyRadialSlotsNode(node, out, out_error)) return false;
            continue;
        }
        if (const SettingSpec* spec = FindSpecByPath(registry, section_prefix, key)) {
            if (!ApplySpecNode(*spec, node, out, out_error)) return false;
        } else if (Opt<UnknownTomlValue> preserved = ExtractUnknownNode(node)) {
            PreserveUnknownEntry(out, section_prefix, key, std::move(*preserved));
        }
    }
    return true;
}

template <class T> ct::Array MakeTomlArray(const std::vector<T>& items) {
    ct::Array arr;
    arr.reserve(items.size());
    for (const T& item : items) arr.emplace_back(ct::Value{item});
    return arr;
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
        if (const Opt<i32> raw = ReadSettingInt(spec, settings)) {
            i32 value = *raw;
            if (spec.int_normalizer == IntNormalizerKind::FrameLimit) value = NormalizeSettingInt(spec, value);
            if (spec.has_hard_int_bounds) {
                value = core::ClampTo<i32>(static_cast<i64>(value), spec.hard_int_min, spec.hard_int_max);
            }
            const StrView name = ChoiceConfigName(spec, value);
            target.Set(key, (spec.config_as_int || name.empty()) ? ct::Value{static_cast<i64>(value)}
                                                                 : ct::Value{Str{name}});
        }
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
            target.Set(key, ct::Value{MakeTomlArray(*list)});
        }
        return;
    }
}

void WriteExtraArrays(ct::Table& root, const ClientSettings& settings) {
    if (settings.video.glow_colors != VideoSettings{}.glow_colors) {
        ct::Array colors;
        usize active = settings.video.glow_colors.size();
        while (active > 0u && settings.video.glow_colors[active - 1u] < 0) --active;
        for (usize i = 0u; i < active; ++i) {
            colors.emplace_back(ct::Value{static_cast<i64>(core::ClampTo<i32>(
                static_cast<i64>(settings.video.glow_colors[i]), i64{0}, static_cast<i64>(kMaxRgb24)))});
        }
        root.EnsureTable("video").Set("glow_colors", ct::Value{std::move(colors)});
    }
    if (settings.gameplay.radial_slots != GameplaySettings{}.radial_slots) {
        ct::Array slots;
        slots.reserve(settings.gameplay.radial_slots.size());
        for (const Str& slot : settings.gameplay.radial_slots) slots.emplace_back(ct::Value{slot});
        root.EnsureTable("gameplay").Set("radial_slots", ct::Value{std::move(slots)});
    }
}

void WritePreservedUnknowns(ct::Table& root, const ClientSettings& settings, const ISettingsRegistry& registry) {
    for (const UnknownTomlEntry& entry : settings.preserved_unknown_toml) {
        if (entry.key.empty() || FindSpecByPath(registry, entry.section, entry.key) != nullptr) continue;
        ct::Table& target = entry.section.empty() ? root : root.EnsureTable(entry.section);
        std::visit(
            [&target, &entry](const auto& val) {
                using T = std::decay_t<decltype(val)>;
                if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, i64> || std::is_same_v<T, f64> ||
                              std::is_same_v<T, Str>) {
                    target.Set(entry.key, ct::Value{val});
                } else {
                    target.Set(entry.key, ct::Value{MakeTomlArray(val)});
                }
            },
            entry.value);
    }
}

} // namespace

bool ParseSettingsToml(StrView toml_text, ClientSettings& out, Str* out_error) {
    return ParseSettingsToml(toml_text, DefaultSettingsRegistry(), out, out_error);
}

bool ParseSettingsToml(StrView toml_text, const ISettingsRegistry& registry, ClientSettings& out, Str* out_error,
                       bool* has_video_tuning) {
    const auto parsed = core::toml::ParseText(toml_text);
    if (!parsed) return internal::SetError(out_error, parsed.error());
    if (!ValidateSchemaVersion(*parsed, out_error)) return false;

    ClientSettings candidate = out;
    if (!ApplyTable(*parsed, StrView{}, registry, candidate, out_error)) return false;
    if (has_video_tuning) {
        const auto* video = parsed->GetTable("video");
        // Overlay toggles layer onto the automatic hardware preset, even after the first settings save.
        *has_video_tuning = video && std::ranges::any_of(video->entries, [](const auto& entry) {
                                const auto& key = entry.first;
                                return key != "precise_geometry" && key != "post_aa_mode" && key != "reduced_motion" &&
                                       key != "camera_lock";
                            });
    }
    out = std::move(candidate);
    return true;
}

core::Expected<Str, Str> UpdateSettingsToml(StrView text, const ClientSettings& before, const ClientSettings& after) {
    auto root = ct::ParseText(text);
    if (!root) return std::unexpected(root.error());
    ClientSettings existing;
    Str error;
    if (!ValidateSchemaVersion(*root, &error) || !ApplyTable(*root, {}, DefaultSettingsRegistry(), existing, &error))
        return std::unexpected(error);
    if (root->entries.empty()) root->Set("schema_version", ct::Value{static_cast<i64>(kSettingsSchemaVersion)});
    // Write only user changes. CLI overrides and presets are already present in the opening snapshot.
    for (const auto& spec : BuiltinSettingSpecs()) {
        bool changed = false;
        switch (spec.kind) {
        case SettingKind::Bool:
            changed = ReadSettingBool(spec, before) != ReadSettingBool(spec, after);
            break;
        case SettingKind::Choice:
        case SettingKind::IntRange:
            changed = ReadSettingInt(spec, before) != ReadSettingInt(spec, after);
            break;
        case SettingKind::FloatRange:
            changed = ReadSettingFloat(spec, before) != ReadSettingFloat(spec, after);
            break;
        case SettingKind::String:
        case SettingKind::StringList:
            continue;
        }
        if (!changed) continue;
        const auto* section = root->find(SettingConfigSection(spec));
        if (section && !section->IsTable()) return std::unexpected(Str{"invalid settings section"});
        WriteSpecToToml(*root, spec, after);
    }
    return ct::Serialize(*root);
}

Str SerializeSettingsToml(const ClientSettings& settings) {
    return SerializeSettingsToml(settings, DefaultSettingsRegistry());
}

Str SerializeSettingsToml(const ClientSettings& settings, const ISettingsRegistry& registry) {
    core::toml::Table root;
    root.Set("schema_version", core::toml::Value{static_cast<i64>(kSettingsSchemaVersion)});
    for (const SettingSpec* spec : registry.RegisteredSpecs()) {
        if (spec != nullptr) WriteSpecToToml(root, *spec, settings);
    }
    WriteExtraArrays(root, settings);
    WritePreservedUnknowns(root, settings, registry);
    return core::toml::Serialize(root);
}

} // namespace client::settings
