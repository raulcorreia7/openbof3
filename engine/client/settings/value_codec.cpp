#include <engine/core/strings.hpp>

#include "settings_internal.hpp"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <format>
#include <utility>
#include <variant>

namespace client::settings {
namespace {

template <class T> struct SettingTraits;

template <> struct SettingTraits<bool> {
    static constexpr auto kGet = &internal::BuiltinAccessor::get_bool;
    static constexpr auto kSet = &internal::BuiltinAccessor::set_bool;
    static constexpr bool MatchesKind(SettingKind k) noexcept { return k == SettingKind::Bool; }
    static bool Fallback(const SettingSpec&) noexcept { return false; }
};

template <> struct SettingTraits<i32> {
    static constexpr auto kGet = &internal::BuiltinAccessor::get_int;
    static constexpr auto kSet = &internal::BuiltinAccessor::set_int;
    static constexpr bool MatchesKind(SettingKind k) noexcept {
        return k == SettingKind::IntRange || k == SettingKind::Choice;
    }
    static i32 Fallback(const SettingSpec& spec) noexcept {
        return (spec.kind == SettingKind::Choice && !spec.choices.empty()) ? spec.choices.front().value : spec.int_min;
    }
};

template <> struct SettingTraits<f32> {
    static constexpr auto kGet = &internal::BuiltinAccessor::get_float;
    static constexpr auto kSet = &internal::BuiltinAccessor::set_float;
    static constexpr bool MatchesKind(SettingKind k) noexcept { return k == SettingKind::FloatRange; }
    static f32 Fallback(const SettingSpec& spec) noexcept { return spec.float_min; }
};

template <> struct SettingTraits<Str> {
    static constexpr auto kGet = &internal::BuiltinAccessor::get_string;
    static constexpr auto kSet = &internal::BuiltinAccessor::set_string;
    static constexpr bool MatchesKind(SettingKind k) noexcept { return k == SettingKind::String; }
    static Str Fallback(const SettingSpec&) { return Str{}; }
};

template <> struct SettingTraits<std::vector<Str>> {
    static constexpr auto kGet = &internal::BuiltinAccessor::get_string_list;
    static constexpr auto kSet = &internal::BuiltinAccessor::set_string_list;
    static constexpr bool MatchesKind(SettingKind k) noexcept { return k == SettingKind::StringList; }
    static std::vector<Str> Fallback(const SettingSpec&) { return {}; }
};

template <class T> [[nodiscard]] Opt<T> ReadSetting(const SettingSpec& spec, const ClientSettings& settings) {
    using Traits = SettingTraits<T>;
    if (const auto* acc = internal::FindBuiltinAccessor(spec.builtin_binding)) {
        const auto getter = acc->*Traits::kGet;
        return getter != nullptr ? Opt<T>{getter(settings)} : std::nullopt;
    }
    if (!Traits::MatchesKind(spec.kind)) return std::nullopt;
    if (const auto* stored = internal::FindDynamicValue(settings, spec.id)) {
        if (const auto* v = std::get_if<T>(stored)) return *v;
    }
    if (const auto* def = std::get_if<T>(&spec.default_value)) return *def;
    return Traits::Fallback(spec);
}

template <class T, class Arg = T>
[[nodiscard]] bool WriteSetting(const SettingSpec& spec, ClientSettings& settings, Arg&& value) {
    using Traits = SettingTraits<T>;
    if (const auto* acc = internal::FindBuiltinAccessor(spec.builtin_binding)) {
        const auto setter = acc->*Traits::kSet;
        if (setter == nullptr) return false;
        setter(settings, std::forward<Arg>(value));
        return true;
    }
    if (!Traits::MatchesKind(spec.kind)) return false;
    internal::StoreDynamicValue(settings, spec.id, T{std::forward<Arg>(value)});
    return true;
}

[[nodiscard]] constexpr i32 NormalizeFrameLimit(i64 raw) noexcept {
    if (raw <= static_cast<i64>(kFrameLimitUnlimited)) return kFrameLimitUnlimited;
    if (raw == static_cast<i64>(kFrameLimitAdaptive)) return kFrameLimitAdaptive;
    if (raw == static_cast<i64>(kFrameLimitFollowVsync)) return kFrameLimitFollowVsync;
    return core::ClampTo<i32>(raw, static_cast<i64>(kMinExplicitFrameLimitFps),
                              static_cast<i64>(kMaxExplicitFrameLimitFps));
}

[[nodiscard]] Opt<i64> ParseStrictI64(StrView text) noexcept {
    if (text.empty()) return std::nullopt;
    i64 num = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), num);
    return (ec == std::errc{} && ptr == text.data() + text.size()) ? Opt<i64>{num} : std::nullopt;
}

[[nodiscard]] Opt<bool> ParseBoolToken(StrView text) {
    const Str lower = core::ToLowerAscii(core::TrimAscii(text));
    if (lower == "true" || lower == "1" || lower == "on" || lower == "yes") return true;
    if (lower == "false" || lower == "0" || lower == "off" || lower == "no") return false;
    return std::nullopt;
}

[[nodiscard]] Str UnquoteToken(StrView token) {
    const StrView trimmed = core::TrimAscii(token);
    if (trimmed.size() >= 2u && trimmed.front() == '"' && trimmed.back() == '"') {
        return Str{trimmed.substr(1u, trimmed.size() - 2u)};
    }
    return Str{trimmed};
}

[[nodiscard]] bool ReadOnlyError(const SettingSpec& spec, Str* out_error) {
    return internal::SetError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
}

} // namespace

namespace internal {

const DynamicSettingValue* FindDynamicValue(const ClientSettings& settings, StrView id) noexcept {
    const auto it = std::ranges::find(settings.dynamic_values, id, &DynamicSettingEntry::id);
    return it == settings.dynamic_values.end() ? nullptr : &it->value;
}

void StoreDynamicValue(ClientSettings& settings, StrView id, DynamicSettingValue value) {
    if (const auto it = std::ranges::find(settings.dynamic_values, id, &DynamicSettingEntry::id);
        it != settings.dynamic_values.end()) {
        it->value = std::move(value);
        return;
    }
    settings.dynamic_values.push_back(DynamicSettingEntry{Str{id}, std::move(value)});
}

bool SetError(Str* out_error, Str message) {
    if (out_error != nullptr) *out_error = std::move(message);
    return false;
}

bool ApplyParsedAssignment(const SettingSpec& spec, StrView trimmed, ClientSettings& out, Str* out_error) {
    switch (spec.kind) {
    case SettingKind::Bool: {
        const Opt<bool> value = ParseBoolToken(trimmed);
        if (!value) return SetError(out_error, std::format(R"(invalid boolean "{}" for "{}")", trimmed, spec.id));
        return WriteSettingBool(spec, out, *value) ? true : ReadOnlyError(spec, out_error);
    }
    case SettingKind::Choice: {
        if (const Opt<i32> named = MatchChoiceToken(spec, trimmed)) {
            return WriteSettingInt(spec, out, *named) ? true : ReadOnlyError(spec, out_error);
        }
        if (const Opt<i64> num = ParseStrictI64(trimmed)) {
            if (const Opt<i32> matched = MatchChoiceValue(spec, *num)) {
                return WriteSettingInt(spec, out, *matched) ? true : ReadOnlyError(spec, out_error);
            }
            if (spec.has_hard_int_bounds) {
                const i32 clamped = core::ClampTo<i32>(*num, spec.hard_int_min, spec.hard_int_max);
                return WriteSettingInt(spec, out, clamped) ? true : ReadOnlyError(spec, out_error);
            }
            return SetError(out_error, std::format(R"(invalid choice "{}" for "{}")", trimmed, spec.id));
        }
        return SetError(out_error, std::format(R"(unknown choice "{}" for "{}")", trimmed, spec.id));
    }
    case SettingKind::IntRange: {
        const Opt<i64> num = ParseStrictI64(trimmed);
        if (!num) return SetError(out_error, std::format(R"(expected integer for "{}" (got "{}"))", spec.id, trimmed));
        return WriteSettingInt(spec, out, NormalizeSettingInt(spec, *num)) ? true : ReadOnlyError(spec, out_error);
    }
    case SettingKind::FloatRange: {
        if (trimmed.empty()) {
            return SetError(out_error, std::format(R"(expected number for "{}" (got "{}"))", spec.id, trimmed));
        }
        const Str buf{trimmed};
        core::c8* end = nullptr;
        errno = 0;
        const f64 parsed = std::strtod(buf.c_str(), &end);
        if (errno == ERANGE || end != buf.c_str() + buf.size() || !std::isfinite(parsed)) {
            return SetError(out_error, std::format(R"(expected finite number for "{}" (got "{}"))", spec.id, trimmed));
        }
        const f32 clamped = std::clamp(static_cast<f32>(parsed), spec.float_min, spec.float_max);
        return WriteSettingFloat(spec, out, clamped) ? true : ReadOnlyError(spec, out_error);
    }
    case SettingKind::String:
        return WriteSettingString(spec, out, UnquoteToken(trimmed)) ? true : ReadOnlyError(spec, out_error);
    case SettingKind::StringList: {
        StrView inner = trimmed;
        if (inner.size() >= 2u && inner.front() == '[' && inner.back() == ']') {
            inner = core::TrimAscii(inner.substr(1u, inner.size() - 2u));
        }
        std::vector<Str> items;
        while (!inner.empty()) {
            const usize comma = inner.find(',');
            items.push_back(UnquoteToken(comma == StrView::npos ? inner : inner.substr(0u, comma)));
            if (comma == StrView::npos) break;
            inner = core::TrimAscii(inner.substr(comma + 1u));
        }
        return WriteSettingStringList(spec, out, std::move(items)) ? true : ReadOnlyError(spec, out_error);
    }
    }
    return SetError(out_error, std::format(R"(unsupported setting kind for "{}")", spec.id));
}

DynamicSettingValue NormalizeDefaultForSpec(const SettingSpec& spec, const DynamicSettingValue& raw) {
    switch (spec.kind) {
    case SettingKind::Bool:
        return std::get_if<bool>(&raw) ? *std::get_if<bool>(&raw) : false;
    case SettingKind::IntRange: {
        const auto* v = std::get_if<i32>(&raw);
        return NormalizeSettingInt(spec, v != nullptr ? static_cast<i64>(*v) : static_cast<i64>(spec.int_min));
    }
    case SettingKind::FloatRange: {
        const auto* v = std::get_if<f32>(&raw);
        const f32 val = v != nullptr ? *v : spec.float_min;
        return std::isfinite(val) ? std::clamp(val, spec.float_min, spec.float_max) : spec.float_min;
    }
    case SettingKind::Choice:
        if (const auto* i = std::get_if<i32>(&raw)) {
            if (const Opt<i32> matched = MatchChoiceValue(spec, static_cast<i64>(*i))) return *matched;
        }
        if (const auto* s = std::get_if<Str>(&raw)) {
            if (const Opt<i32> matched = MatchChoiceToken(spec, *s)) return *matched;
        }
        return spec.choices.empty() ? i32{0} : spec.choices.front().value;
    case SettingKind::String:
        return std::get_if<Str>(&raw) ? *std::get_if<Str>(&raw) : Str{};
    case SettingKind::StringList:
        return std::get_if<std::vector<Str>>(&raw) ? *std::get_if<std::vector<Str>>(&raw) : std::vector<Str>{};
    }
    return std::monostate{};
}

DynamicSettingValue CoerceUnknownToml(const SettingSpec& spec, const UnknownTomlValue& raw) {
    Opt<DynamicSettingValue> coerced = std::visit(
        [&spec](const auto& val) -> Opt<DynamicSettingValue> {
            using T = std::decay_t<decltype(val)>;
            if constexpr (std::is_same_v<T, bool>) {
                if (spec.kind == SettingKind::Bool) return DynamicSettingValue{val};
            } else if constexpr (std::is_same_v<T, i64>) {
                if (spec.kind == SettingKind::IntRange) return DynamicSettingValue{NormalizeSettingInt(spec, val)};
                if (spec.kind == SettingKind::FloatRange) {
                    return DynamicSettingValue{std::clamp(static_cast<f32>(val), spec.float_min, spec.float_max)};
                }
                if (spec.kind == SettingKind::Choice) {
                    if (const Opt<i32> m = MatchChoiceValue(spec, val)) return DynamicSettingValue{*m};
                }
            } else if constexpr (std::is_same_v<T, f64>) {
                if (spec.kind == SettingKind::FloatRange && std::isfinite(val)) {
                    return DynamicSettingValue{std::clamp(static_cast<f32>(val), spec.float_min, spec.float_max)};
                }
            } else if constexpr (std::is_same_v<T, Str>) {
                if (spec.kind == SettingKind::String) return DynamicSettingValue{val};
                if (spec.kind == SettingKind::Choice) {
                    if (const Opt<i32> m = MatchChoiceToken(spec, val)) return DynamicSettingValue{*m};
                }
            } else if constexpr (std::is_same_v<T, std::vector<Str>>) {
                if (spec.kind == SettingKind::StringList) return DynamicSettingValue{val};
            }
            return std::nullopt;
        },
        raw);
    return coerced ? std::move(*coerced) : NormalizeDefaultForSpec(spec, spec.default_value);
}

} // namespace internal

i32 NormalizeSettingInt(const SettingSpec& spec, i64 raw) noexcept {
    if (spec.int_normalizer == IntNormalizerKind::FrameLimit) return NormalizeFrameLimit(raw);
    return core::ClampTo<i32>(raw, SettingHardIntMin(spec), SettingHardIntMax(spec));
}

Opt<i32> MatchChoiceToken(const SettingSpec& spec, StrView text) noexcept {
    const Str lower = core::ToLowerAscii(core::TrimAscii(text));
    for (const SettingChoice& opt : spec.choices) {
        if (opt.config_name == lower) return opt.value;
    }
    return std::nullopt;
}

Opt<i32> MatchChoiceValue(const SettingSpec& spec, i64 raw) noexcept {
    for (const SettingChoice& opt : spec.choices) {
        if (static_cast<i64>(opt.value) == raw) return opt.value;
    }
    return std::nullopt;
}

StrView ChoiceConfigName(const SettingSpec& spec, i32 value) noexcept {
    for (const SettingChoice& opt : spec.choices) {
        if (opt.value == value) return opt.config_name;
    }
    return {};
}

Opt<bool> ReadSettingBool(const SettingSpec& spec, const ClientSettings& settings) {
    return ReadSetting<bool>(spec, settings);
}

bool WriteSettingBool(const SettingSpec& spec, ClientSettings& settings, bool value) {
    return WriteSetting<bool>(spec, settings, value);
}

Opt<i32> ReadSettingInt(const SettingSpec& spec, const ClientSettings& settings) {
    return ReadSetting<i32>(spec, settings);
}

bool WriteSettingInt(const SettingSpec& spec, ClientSettings& settings, i32 value) {
    return WriteSetting<i32>(spec, settings, value);
}

Opt<f32> ReadSettingFloat(const SettingSpec& spec, const ClientSettings& settings) {
    return ReadSetting<f32>(spec, settings);
}

bool WriteSettingFloat(const SettingSpec& spec, ClientSettings& settings, f32 value) {
    return WriteSetting<f32>(spec, settings, value);
}

Opt<Str> ReadSettingString(const SettingSpec& spec, const ClientSettings& settings) {
    return ReadSetting<Str>(spec, settings);
}

bool WriteSettingString(const SettingSpec& spec, ClientSettings& settings, StrView value) {
    return WriteSetting<Str>(spec, settings, value);
}

Opt<std::vector<Str>> ReadSettingStringList(const SettingSpec& spec, const ClientSettings& settings) {
    return ReadSetting<std::vector<Str>>(spec, settings);
}

bool WriteSettingStringList(const SettingSpec& spec, ClientSettings& settings, std::vector<Str> value) {
    return WriteSetting<std::vector<Str>>(spec, settings, std::move(value));
}

} // namespace client::settings
