#pragma once

#include <engine/core/scalars.hpp>

#include <bit>
#include <concepts>
#include <cstring>
#include <optional>
#include <span>
#include <type_traits>
#include <vector>

namespace core {

// Byte types that may alias any object storage.
template <class B>
concept byte_like = std::same_as<std::remove_cv_t<B>, std::byte> || std::same_as<std::remove_cv_t<B>, unsigned char> ||
                    std::same_as<std::remove_cv_t<B>, char>;

} // namespace core

namespace core::detail {
template <byte_like B> [[nodiscard]] constexpr core::u8 Octet(B byte) noexcept {
    return static_cast<core::u8>(static_cast<unsigned char>(byte));
}

template <std::unsigned_integral T, bool big_endian>
[[nodiscard]] constexpr unsigned ShiftOf(core::usize index) noexcept {
    return static_cast<unsigned>((big_endian ? sizeof(T) - 1 - index : index) * kBitsPerByte);
}

template <std::unsigned_integral T, bool big_endian, byte_like B>
[[nodiscard]] constexpr T Load(const B* bytes) noexcept {
    if !consteval {
        T value{};
        std::memcpy(&value, bytes, sizeof(T));
        if constexpr ((big_endian && std::endian::native == std::endian::little) ||
                      (!big_endian && std::endian::native == std::endian::big)) {
            value = std::byteswap(value);
        }
        return value;
    }
    T value = 0;
    for (core::usize i = 0; i < sizeof(T); ++i)
        value = static_cast<T>(value | static_cast<T>(static_cast<T>(Octet(bytes[i])) << ShiftOf<T, big_endian>(i)));
    return value;
}

template <std::unsigned_integral T, bool big_endian, byte_like B> constexpr void Store(B* bytes, T value) noexcept {
    if !consteval {
        if constexpr ((big_endian && std::endian::native == std::endian::little) ||
                      (!big_endian && std::endian::native == std::endian::big)) {
            value = std::byteswap(value);
        }
        std::memcpy(bytes, &value, sizeof(T));
        return;
    }
    for (core::usize i = 0; i < sizeof(T); ++i)
        bytes[i] = static_cast<B>(static_cast<core::u8>(value >> ShiftOf<T, big_endian>(i)));
}

[[nodiscard]] constexpr bool Fits(core::usize size, core::usize offset, core::usize count) noexcept {
    return offset <= size && count <= size - offset;
}
} // namespace core::detail

namespace core {

// Unchecked forms: the caller has already proven that sizeof(T) bytes are readable.
template <std::unsigned_integral T, byte_like B> [[nodiscard]] constexpr T LoadLe(const B* bytes) noexcept {
    return detail::Load<T, false>(bytes);
}

template <std::unsigned_integral T, byte_like B> [[nodiscard]] constexpr T LoadBe(const B* bytes) noexcept {
    return detail::Load<T, true>(bytes);
}

template <std::unsigned_integral T, byte_like B> constexpr void StoreLe(B* bytes, T value) noexcept {
    detail::Store<T, false>(bytes, value);
}

// Checked forms: no read or write happens unless offset..offset+sizeof(T) is inside the span.
template <std::unsigned_integral T, byte_like B, core::usize E>
[[nodiscard]] constexpr std::optional<T> ReadLe(std::span<B, E> bytes, core::usize offset) noexcept {
    if (!detail::Fits(bytes.size(), offset, sizeof(T))) return std::nullopt;
    return LoadLe<T>(bytes.data() + offset);
}

template <std::unsigned_integral T, byte_like B, core::usize E>
[[nodiscard]] constexpr std::optional<T> ReadBe(std::span<B, E> bytes, core::usize offset) noexcept {
    if (!detail::Fits(bytes.size(), offset, sizeof(T))) return std::nullopt;
    return LoadBe<T>(bytes.data() + offset);
}

template <std::unsigned_integral T, byte_like B, core::usize E>
    requires(!std::is_const_v<B>)
[[nodiscard]] constexpr bool WriteLe(std::span<B, E> bytes, core::usize offset, T value) noexcept {
    if (!detail::Fits(bytes.size(), offset, sizeof(T))) return false;
    StoreLe(bytes.data() + offset, value);
    return true;
}

template <std::unsigned_integral T, class Buf>
    requires byte_like<typename Buf::value_type> && requires(Buf& b, core::usize n) {
        { b.size() } -> std::convertible_to<core::usize>;
        b.resize(n);
        { b.data() } -> std::convertible_to<typename Buf::value_type*>;
    }
void AppendLe(Buf& out, T value) {
    const core::usize offset = out.size();
    out.resize(offset + sizeof(T));
    StoreLe(out.data() + offset, value);
}

// The caller chooses the wire width and ensures the input fits it and does not alias out.
template <std::unsigned_integral Length>
void AppendLengthPrefixed(std::vector<std::byte>& out, std::span<const std::byte> bytes) {
    AppendLe(out, static_cast<Length>(bytes.size()));
    out.insert(out.end(), bytes.begin(), bytes.end());
}

// Sequential bounded reader. A failed read leaves the position unchanged.
class ByteReader {
public:
    template <byte_like B, core::usize E>
    explicit ByteReader(std::span<B, E> bytes) noexcept : m_bytes(std::as_bytes(bytes)) {}

    [[nodiscard]] core::usize Position() const noexcept { return m_position; }
    [[nodiscard]] core::usize Remaining() const noexcept { return m_bytes.size() - m_position; }

    template <std::unsigned_integral T> [[nodiscard]] std::optional<T> Le() noexcept {
        return Advance(ReadLe<T>(m_bytes, m_position));
    }

    template <std::unsigned_integral T> [[nodiscard]] std::optional<T> Be() noexcept {
        return Advance(ReadBe<T>(m_bytes, m_position));
    }

    [[nodiscard]] std::optional<std::span<const std::byte>> Take(core::usize count) noexcept {
        if (count > Remaining()) return std::nullopt;
        const auto taken = m_bytes.subspan(m_position, count);
        m_position += count;
        return taken;
    }

private:
    template <class T> std::optional<T> Advance(std::optional<T> value) noexcept {
        if (value) m_position += sizeof(T);
        return value;
    }

    std::span<const std::byte> m_bytes;
    core::usize m_position = 0;
};

} // namespace core
