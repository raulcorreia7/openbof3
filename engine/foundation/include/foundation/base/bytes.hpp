#pragma once

#include <foundation/base/scalars.hpp>

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <type_traits>
#include <vector>

namespace foundation::base {

// Byte types that may alias any object storage.
template <class B>
concept byte_like = std::same_as<std::remove_cv_t<B>, std::byte> || std::same_as<std::remove_cv_t<B>, unsigned char> ||
                    std::same_as<std::remove_cv_t<B>, char>;

namespace detail {
template <byte_like B> [[nodiscard]] constexpr scalars::u8 octet(B byte) noexcept {
    return static_cast<scalars::u8>(static_cast<unsigned char>(byte));
}

template <std::unsigned_integral T, bool big_endian>
[[nodiscard]] constexpr unsigned shift_of(scalars::usize index) noexcept {
    return static_cast<unsigned>((big_endian ? sizeof(T) - 1 - index : index) * 8);
}

template <std::unsigned_integral T, bool big_endian, byte_like B>
[[nodiscard]] constexpr T load(const B* bytes) noexcept {
    T value = 0;
    for (scalars::usize i = 0; i < sizeof(T); ++i)
        value = static_cast<T>(value | static_cast<T>(static_cast<T>(octet(bytes[i])) << shift_of<T, big_endian>(i)));
    return value;
}

template <std::unsigned_integral T, bool big_endian, byte_like B> constexpr void store(B* bytes, T value) noexcept {
    for (scalars::usize i = 0; i < sizeof(T); ++i)
        bytes[i] = static_cast<B>(static_cast<scalars::u8>(value >> shift_of<T, big_endian>(i)));
}

[[nodiscard]] constexpr bool fits(scalars::usize size, scalars::usize offset, scalars::usize count) noexcept {
    return offset <= size && count <= size - offset;
}
} // namespace detail

// Unchecked forms: the caller has already proven that sizeof(T) bytes are readable.
template <std::unsigned_integral T, byte_like B> [[nodiscard]] constexpr T load_le(const B* bytes) noexcept {
    return detail::load<T, false>(bytes);
}

template <std::unsigned_integral T, byte_like B> [[nodiscard]] constexpr T load_be(const B* bytes) noexcept {
    return detail::load<T, true>(bytes);
}

template <std::unsigned_integral T, byte_like B> constexpr void store_le(B* bytes, T value) noexcept {
    detail::store<T, false>(bytes, value);
}

// Checked forms: no read or write happens unless offset..offset+sizeof(T) is inside the span.
template <std::unsigned_integral T, byte_like B, scalars::usize E>
[[nodiscard]] constexpr std::optional<T> read_le(std::span<B, E> bytes, scalars::usize offset) noexcept {
    if (!detail::fits(bytes.size(), offset, sizeof(T))) return std::nullopt;
    return load_le<T>(bytes.data() + offset);
}

template <std::unsigned_integral T, byte_like B, scalars::usize E>
[[nodiscard]] constexpr std::optional<T> read_be(std::span<B, E> bytes, scalars::usize offset) noexcept {
    if (!detail::fits(bytes.size(), offset, sizeof(T))) return std::nullopt;
    return load_be<T>(bytes.data() + offset);
}

template <std::unsigned_integral T, byte_like B, scalars::usize E>
    requires(!std::is_const_v<B>)
[[nodiscard]] constexpr bool write_le(std::span<B, E> bytes, scalars::usize offset, T value) noexcept {
    if (!detail::fits(bytes.size(), offset, sizeof(T))) return false;
    store_le(bytes.data() + offset, value);
    return true;
}

template <std::unsigned_integral T, byte_like B> void append_le(std::vector<B>& out, T value) {
    std::array<B, sizeof(T)> bytes{};
    store_le(bytes.data(), value);
    out.insert(out.end(), bytes.begin(), bytes.end());
}

// Sequential bounded reader. A failed read leaves the position unchanged.
class byte_reader {
public:
    template <byte_like B, scalars::usize E>
    explicit byte_reader(std::span<B, E> bytes) noexcept : bytes_(std::as_bytes(bytes)) {}

    [[nodiscard]] scalars::usize position() const noexcept { return position_; }
    [[nodiscard]] scalars::usize remaining() const noexcept { return bytes_.size() - position_; }

    template <std::unsigned_integral T> [[nodiscard]] std::optional<T> le() noexcept {
        return advance(read_le<T>(bytes_, position_));
    }

    template <std::unsigned_integral T> [[nodiscard]] std::optional<T> be() noexcept {
        return advance(read_be<T>(bytes_, position_));
    }

    [[nodiscard]] std::optional<std::span<const std::byte>> take(scalars::usize count) noexcept {
        if (count > remaining()) return std::nullopt;
        const auto taken = bytes_.subspan(position_, count);
        position_ += count;
        return taken;
    }

private:
    template <class T> std::optional<T> advance(std::optional<T> value) noexcept {
        if (value) position_ += sizeof(T);
        return value;
    }

    std::span<const std::byte> bytes_;
    scalars::usize position_ = 0;
};

} // namespace foundation::base
