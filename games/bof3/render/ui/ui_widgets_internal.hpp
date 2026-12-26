#pragma once

// Zero-allocation stack string formatter for per-frame UI widget rendering.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <format>

namespace bof3::ui {

template <::core::usize N = 96u> struct StackText {
    std::array<char, N> buf{};
    ::core::usize len = 0u;

    [[nodiscard]] ::core::StrView View() const noexcept { return ::core::StrView{buf.data(), len}; }
};

template <::core::usize N = 96u, class... Args>
[[nodiscard]] StackText<N> FormatStack(std::format_string<Args...> fmt, Args&&... args) noexcept {
    StackText<N> out{};
    const auto res = std::format_to_n(out.buf.data(), static_cast<std::ptrdiff_t>(N - 1u), fmt,
                                      std::forward<Args>(args)...);
    out.len = static_cast<::core::usize>(res.out - out.buf.data());
    out.buf[out.len] = '\0';
    return out;
}

} // namespace bof3::ui
