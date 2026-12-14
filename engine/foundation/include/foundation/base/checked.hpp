#pragma once

#include <concepts>
#include <limits>
#include <optional>
#include <type_traits>
#include <utility>

namespace foundation::base {

// Signed and unsigned integer types, without bool and the character types, which std::in_range
// and arithmetic on them do not support.
template <class T>
concept integer = std::integral<T> && !std::same_as<std::remove_cv_t<T>, bool> &&
                  !std::same_as<std::remove_cv_t<T>, char> && !std::same_as<std::remove_cv_t<T>, wchar_t> &&
                  !std::same_as<std::remove_cv_t<T>, char8_t> && !std::same_as<std::remove_cv_t<T>, char16_t> &&
                  !std::same_as<std::remove_cv_t<T>, char32_t>;

template <class T>
concept unsigned_integer = integer<T> && std::unsigned_integral<T>;

template <unsigned_integer T>
[[nodiscard]] constexpr std::optional<T> checked_add(T lhs, T rhs) noexcept {
    if (lhs > std::numeric_limits<T>::max() - rhs) return std::nullopt;
    return static_cast<T>(lhs + rhs);
}

// Rounds up to any nonzero alignment, so callers need not prove a power of two.
template <unsigned_integer T>
[[nodiscard]] constexpr std::optional<T> checked_align_up(T value, T alignment) noexcept {
    if (alignment == 0) return std::nullopt;
    const T remainder = static_cast<T>(value % alignment);
    if (remainder == 0) return value;
    return checked_add(value, static_cast<T>(alignment - remainder));
}

template <integer To, integer From>
[[nodiscard]] constexpr std::optional<To> checked_cast(From value) noexcept {
    if (!std::in_range<To>(value)) return std::nullopt;
    return static_cast<To>(value);
}

}
