#pragma once

// Internal constants and helpers shared across LuauRuntime translation units.

#include <bof3/components.hpp>
#include <bof3/types.hpp>

#include "luau_runtime.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <utility>
#include <vector>

namespace bof3::scripting::detail {

inline constexpr u32 kFirstCustomAreaIndex = 250u;
inline constexpr u32 kDefaultAreaTilePixels = 16u;
inline constexpr u32 kDefaultAtlasTilesPerAxis = 4u;
inline constexpr u32 kDefaultCustomAreaSize = 16u;
inline constexpr u32 kMaxCustomAreaSize = 256u;
inline constexpr usize kRgbaChannels = 4u;
inline constexpr u8 kWallCellCode = 0xf0u;
inline constexpr usize kBitsPerWord = 64u;
inline constexpr StrView kBaseSeedWriter = "base";
inline constexpr usize kWeatherNameCount = 6u;
inline constexpr std::array<StrView, kWeatherNameCount> kWeatherNames{
    {"clear", "rain", "snow", "fog", "sandstorm", "storm"}};

using ApiResult = Expected<std::vector<sim::LuauScalar>, Str>;

struct GuardReset {
    bool& flag;
    explicit GuardReset(bool& f) noexcept : flag(f) { flag = true; }
    ~GuardReset() { flag = false; }

    GuardReset(const GuardReset&) = delete;
    GuardReset& operator=(const GuardReset&) = delete;
    GuardReset(GuardReset&&) = delete;
    GuardReset& operator=(GuardReset&&) = delete;
};

[[nodiscard]] inline f64 NumOr(const sim::PrototypeRecord& rec, StrView key, f64 fallback) noexcept {
    const auto it = rec.numbers.find(Str(key));
    return it != rec.numbers.end() ? it->second : fallback;
}

[[nodiscard]] inline Str StrOr(const sim::PrototypeRecord& rec, StrView key, StrView fallback = {}) {
    const auto it = rec.strings.find(Str(key));
    return it != rec.strings.end() ? it->second : Str(fallback);
}

[[nodiscard]] inline bool FlagOr(const sim::PrototypeRecord& rec, StrView key, bool fallback) noexcept {
    const auto it = rec.flags.find(Str(key));
    return it != rec.flags.end() ? it->second : fallback;
}

[[nodiscard]] inline Opt<u32> ParsePrefixedIndex(StrView id, StrView prefix) noexcept {
    if (!id.starts_with(prefix)) return {};
    const StrView tail = id.substr(prefix.size());
    if (tail.empty()) return {};
    u32 out = 0u;
    const auto [ptr, ec] = std::from_chars(tail.data(), tail.data() + tail.size(), out);
    if (ec != std::errc{} || ptr != tail.data() + tail.size()) return {};
    return out;
}

[[nodiscard]] inline f64 ScalarNum(const sim::LuauScalar& v, f64 fallback = 0.0) noexcept {
    if (const auto* n = std::get_if<f64>(&v)) return std::isfinite(*n) ? *n : fallback;
    return fallback;
}

[[nodiscard]] inline bool ScalarBool(const sim::LuauScalar& v, bool fallback = false) noexcept {
    if (const auto* b = std::get_if<bool>(&v)) return *b;
    if (const auto* n = std::get_if<f64>(&v)) return *n != 0.0;
    return fallback;
}

[[nodiscard]] inline Str ScalarStr(const sim::LuauScalar& v) {
    if (const auto* s = std::get_if<Str>(&v)) return *s;
    return {};
}

[[nodiscard]] inline sim::LuauScalar EntityScalar(entt::entity e) noexcept {
    return static_cast<f64>(entt::to_integral(e));
}

[[nodiscard]] inline Opt<GameMode> ParseModeName(StrView name) noexcept {
    for (u8 raw = 0u; raw <= static_cast<u8>(GameMode::Ending); ++raw) {
        const auto mode = static_cast<GameMode>(raw);
        if (name == ModeName(mode)) return mode;
    }
    return {};
}

[[nodiscard]] inline Opt<AudioCueKind> ParseAudioCue(StrView name) noexcept {
    for (usize i = 1u; i < kAudioCueTable.size(); ++i) {
        if (kAudioCueTable[i].name == name) return static_cast<AudioCueKind>(i);
    }
    return {};
}

[[nodiscard]] inline Opt<StrView> ParseWeatherName(const sim::LuauScalar& value) noexcept {
    if (const auto* text = std::get_if<Str>(&value)) {
        for (const StrView name : kWeatherNames) {
            if (name == *text) return name;
        }
        return {};
    }
    if (const auto* num = std::get_if<f64>(&value); num && std::isfinite(*num) && *num >= 0.0) {
        const auto idx = static_cast<usize>(std::llround(*num));
        if (idx < kWeatherNames.size()) return kWeatherNames[idx];
    }
    return {};
}

inline void CopyIdentityName(CharacterIdentity& ident, StrView name) noexcept {
    ident.name.fill('\0');
    const usize n = std::min(name.size(), CharacterIdentity::kNameCapacity - 1u);
    for (usize i = 0u; i < n; ++i) {
        ident.name[i] = name[i];
    }
}

void BuildDefaultAtlas(FieldMap& map);
[[nodiscard]] FieldMap InitFlatAreaMap(StrView id, StrView display_name, u32 width, u32 height);
void ApplyWallBorder(FieldMap& map);

} // namespace bof3::scripting::detail
