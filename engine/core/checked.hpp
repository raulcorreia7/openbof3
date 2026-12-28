#pragma once

#include <concepts>
#include <limits>
#include <optional>
#include <type_traits>
#include <utility>

namespace core {

// Signed and unsigned integer types, without bool and the character types, which std::in_range
// and arithmetic on them do not support.
template <class T>
concept integer =
    std::integral<T> && !std::same_as<std::remove_cv_t<T>, bool> && !std::same_as<std::remove_cv_t<T>, char> &&
    !std::same_as<std::remove_cv_t<T>, wchar_t> && !std::same_as<std::remove_cv_t<T>, char8_t> &&
    !std::same_as<std::remove_cv_t<T>, char16_t> && !std::same_as<std::remove_cv_t<T>, char32_t>;

template <class T>
concept unsigned_integer = integer<T> && std::unsigned_integral<T>;

template <unsigned_integer T> [[nodiscard]] constexpr std::optional<T> CheckedAdd(T lhs, T rhs) noexcept {
    if (lhs > std::numeric_limits<T>::max() - rhs) return std::nullopt;
    return static_cast<T>(lhs + rhs);
}

template <unsigned_integer T> [[nodiscard]] constexpr std::optional<T> CheckedMul(T lhs, T rhs) noexcept {
    if (lhs == 0 || rhs == 0) return T{0};
    if (lhs > std::numeric_limits<T>::max() / rhs) return std::nullopt;
    return static_cast<T>(lhs * rhs);
}

template <integer T> [[nodiscard]] constexpr T SaturatingAdd(T lhs, T rhs) noexcept {
    constexpr T kMax = std::numeric_limits<T>::max();
    if constexpr (std::is_signed_v<T>) {
        constexpr T kMin = std::numeric_limits<T>::min();
        if (rhs > 0 && lhs > kMax - rhs) return kMax;
        if (rhs < 0 && lhs < kMin - rhs) return kMin;
        return static_cast<T>(lhs + rhs);
    } else {
        return lhs > kMax - rhs ? kMax : static_cast<T>(lhs + rhs);
    }
}

template <integer T> [[nodiscard]] constexpr T SaturatingSub(T lhs, T rhs) noexcept {
    constexpr T kMin = std::numeric_limits<T>::min();
    if constexpr (std::is_signed_v<T>) {
        constexpr T kMax = std::numeric_limits<T>::max();
        if (rhs > 0 && lhs < kMin + rhs) return kMin;
        if (rhs < 0 && lhs > kMax + rhs) return kMax;
        return static_cast<T>(lhs - rhs);
    } else {
        return lhs < rhs ? T{0} : static_cast<T>(lhs - rhs);
    }
}

template <integer T> [[nodiscard]] constexpr T SaturatingMul(T lhs, T rhs) noexcept {
    if (lhs == 0 || rhs == 0) return T{0};
    constexpr T kMax = std::numeric_limits<T>::max();
    if constexpr (std::is_signed_v<T>) {
        constexpr T kMin = std::numeric_limits<T>::min();
        if (lhs > 0) {
            if (rhs > 0) return lhs > kMax / rhs ? kMax : static_cast<T>(lhs * rhs);
            return rhs < kMin / lhs ? kMin : static_cast<T>(lhs * rhs);
        }
        if (rhs > 0) return lhs < kMin / rhs ? kMin : static_cast<T>(lhs * rhs);
        return lhs < kMax / rhs ? kMax : static_cast<T>(lhs * rhs);
    } else {
        return lhs > kMax / rhs ? kMax : static_cast<T>(lhs * rhs);
    }
}

// Rounds up to any nonzero alignment, so callers need not prove a power of two.
template <unsigned_integer T> [[nodiscard]] constexpr std::optional<T> CheckedAlignUp(T value, T alignment) noexcept {
    if (alignment == 0) return std::nullopt;
    const T remainder = static_cast<T>(value % alignment);
    if (remainder == 0) return value;
    return CheckedAdd(value, static_cast<T>(alignment - remainder));
}

template <integer To, integer From> [[nodiscard]] constexpr std::optional<To> CheckedCast(From value) noexcept {
    if (!std::in_range<To>(value)) return std::nullopt;
    return static_cast<To>(value);
}

} // namespace core
