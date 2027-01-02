#pragma once

#include <type_traits>
#include <utility>

namespace vfx {

template <class E> inline constexpr bool kEnableBitmaskFlags = false;

template <class E>
concept BitmaskEnum = std::is_enum_v<E> && kEnableBitmaskFlags<E>;

template <BitmaskEnum E> class Flags {
public:
    using Enum = E;
    using Bits = std::underlying_type_t<E>;

    constexpr Flags() noexcept = default;
    constexpr explicit Flags(Bits bits) noexcept : m_bits(bits) {}
    constexpr Flags(E value) noexcept : m_bits(static_cast<Bits>(value)) {}

    [[nodiscard]] constexpr Bits Raw() const noexcept { return m_bits; }
    [[nodiscard]] constexpr bool Empty() const noexcept { return m_bits == Bits{0}; }
    [[nodiscard]] constexpr bool Has(E flag) const noexcept {
        const auto mask = static_cast<Bits>(flag);
        return (m_bits & mask) == mask;
    }
    [[nodiscard]] constexpr bool Any(Flags other) const noexcept { return (m_bits & other.m_bits) != Bits{0}; }
    [[nodiscard]] constexpr bool None(Flags other) const noexcept { return (m_bits & other.m_bits) == Bits{0}; }

    constexpr Flags& Set(E flag) noexcept {
        m_bits = static_cast<Bits>(m_bits | static_cast<Bits>(flag));
        return *this;
    }
    constexpr Flags& Clear(E flag) noexcept {
        m_bits = static_cast<Bits>(m_bits & static_cast<Bits>(~static_cast<Bits>(flag)));
        return *this;
    }
    constexpr Flags& SetIf(E flag, bool enabled) noexcept { return enabled ? Set(flag) : Clear(flag); }

    [[nodiscard]] constexpr friend Flags operator|(Flags a, Flags b) noexcept {
        return Flags{static_cast<Bits>(a.m_bits | b.m_bits)};
    }
    [[nodiscard]] constexpr friend Flags operator&(Flags a, Flags b) noexcept {
        return Flags{static_cast<Bits>(a.m_bits & b.m_bits)};
    }
    [[nodiscard]] constexpr friend Flags operator^(Flags a, Flags b) noexcept {
        return Flags{static_cast<Bits>(a.m_bits ^ b.m_bits)};
    }
    [[nodiscard]] constexpr friend Flags operator~(Flags a) noexcept { return Flags{static_cast<Bits>(~a.m_bits)}; }
    constexpr friend Flags& operator|=(Flags& a, Flags b) noexcept { return a = a | b; }
    constexpr friend Flags& operator&=(Flags& a, Flags b) noexcept { return a = a & b; }
    constexpr friend Flags& operator^=(Flags& a, Flags b) noexcept { return a = a ^ b; }
    [[nodiscard]] constexpr friend bool operator==(Flags a, Flags b) noexcept = default;

private:
    Bits m_bits{0};
};

template <BitmaskEnum E> [[nodiscard]] constexpr Flags<E> operator|(E a, E b) noexcept {
    return Flags<E>{a} | Flags<E>{b};
}

template <class E>
    requires std::is_enum_v<E>
class StateSlot {
public:
    constexpr StateSlot() noexcept = default;
    constexpr explicit StateSlot(E initial) noexcept : m_state(initial) {}

    [[nodiscard]] constexpr E Get() const noexcept { return m_state; }
    [[nodiscard]] constexpr bool Is(E expected) const noexcept { return m_state == expected; }

    template <class Pred> constexpr bool TransitionTo(E next, Pred&& allow) noexcept {
        if (m_state == next) return true;
        if (!std::forward<Pred>(allow)(m_state, next)) return false;
        m_state = next;
        return true;
    }

    constexpr void Reset(E next) noexcept { m_state = next; }

private:
    E m_state{};
};

template <class... Ts> struct Overload : Ts... {
    using Ts::operator()...;
};

template <class... Ts> Overload(Ts...) -> Overload<Ts...>;

template <class T, class... Cases>
[[nodiscard]] constexpr decltype(auto) Match(T&& value, Cases&&... cases) noexcept(
    noexcept(Overload<std::decay_t<Cases>...>{std::forward<Cases>(cases)...}(std::forward<T>(value)))) {
    return Overload<std::decay_t<Cases>...>{std::forward<Cases>(cases)...}(std::forward<T>(value));
}

} // namespace vfx
