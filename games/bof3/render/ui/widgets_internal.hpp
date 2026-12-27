#pragma once

// Zero-allocation stack string formatter and shared stat colors for UI widget rendering.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <contract/game_module.hpp>
#include <format>

namespace bof3::ui {

inline constexpr sdk::ColorRGBA kCriticalStatColor{0.95f, 0.32f, 0.32f, 1.0f};
inline constexpr sdk::ColorRGBA kLowStatColor{1.0f, 0.85f, 0.30f, 1.0f};
inline constexpr sdk::ColorRGBA kBattleHpColor{0.25f, 0.85f, 0.42f, 1.0f};
inline constexpr ::core::i64 kLowStatDenominator = 4;

[[nodiscard]] inline sdk::ColorRGBA ResolveHpColor(::core::i64 hp, ::core::i64 max_hp, sdk::ColorRGBA normal) noexcept {
    if (hp <= 1) return kCriticalStatColor;
    if (max_hp > 0 && hp * kLowStatDenominator < max_hp) return kLowStatColor;
    return normal;
}

[[nodiscard]] inline sdk::ColorRGBA ResolveApColor(::core::i64 ap, ::core::i64 max_ap, bool ko,
                                                   sdk::ColorRGBA normal) noexcept {
    if (ko || ap <= 0) return kCriticalStatColor;
    if (max_ap > 0 && ap * kLowStatDenominator < max_ap) return kLowStatColor;
    return normal;
}

inline constexpr ::core::usize kDefaultStackTextCap = 96u;

template <::core::usize N = kDefaultStackTextCap> struct StackText {
    std::array<char, N> buf{};
    ::core::usize len = 0u;

    [[nodiscard]] ::core::StrView View() const noexcept { return ::core::StrView{buf.data(), len}; }
};

template <::core::usize N = kDefaultStackTextCap, class... Args>
[[nodiscard]] StackText<N> FormatStack(std::format_string<Args...> fmt, Args&&... args) {
    StackText<N> out{};
    const auto res =
        std::format_to_n(out.buf.data(), static_cast<::core::isize>(N - 1u), fmt, std::forward<Args>(args)...);
    out.len = static_cast<::core::usize>(res.out - out.buf.data());
    out.buf[out.len] = '\0';
    return out;
}

} // namespace bof3::ui
