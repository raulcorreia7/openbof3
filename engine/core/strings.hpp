#pragma once

// Normative C++23 4-tier UTF-8 game string contract.
//   1. StrID                   - 8-byte compile-time hashed/interned identifier
//   2. StrView / ZStrView      - non-owning UTF-8 slice (+ guaranteed NUL-terminated view for C interop)
//   3. SmallStr<N> / Str       - inline or heap-owned mutable UTF-8 strings
//   4. TextID                  - stable localized display text key

#include <engine/core/hash.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <charconv>
#include <compare>
#include <concepts>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>

// UTF-8 bytes. Only Str owns the storage.
using Str = std::string;
using StrView = std::string_view;

// Guaranteed NUL-terminated non-owning UTF-8 view (zero-copy C interop)
class ZStrView {
public:
    constexpr ZStrView() noexcept = default;

    template <usize N>
    constexpr ZStrView(const c8 (&literal)[N]) noexcept : m_data(literal), m_size(N > 0 ? N - 1 : 0) {}

    constexpr ZStrView(cstr nul_terminated, usize length) noexcept
        : m_data(nul_terminated ? nul_terminated : ""), m_size(nul_terminated ? length : 0) {}

    constexpr explicit ZStrView(cstr nul_terminated) noexcept
        : m_data(nul_terminated ? nul_terminated : ""),
          m_size(nul_terminated ? std::char_traits<c8>::length(nul_terminated) : 0) {}

    ZStrView(const Str& s) noexcept : m_data(s.c_str()), m_size(s.size()) {}

    [[nodiscard]] constexpr cstr CStr() const noexcept { return m_data; }
    [[nodiscard]] constexpr const c8* data() const noexcept { return m_data; }
    [[nodiscard]] constexpr usize size() const noexcept { return m_size; }
    [[nodiscard]] constexpr bool empty() const noexcept { return m_size == 0; }
    [[nodiscard]] constexpr StrView View() const noexcept { return {m_data, m_size}; }
    constexpr operator StrView() const noexcept { return View(); }

    [[nodiscard]] constexpr bool operator==(StrView rhs) const noexcept { return View() == rhs; }

private:
    cstr m_data = "";
    usize m_size = 0;
};

namespace core {

using ::Str;
using ::StrView;
using ::ZStrView;

// Compile-time 64-bit FNV-1a hash (delegates to canonical core::fnv1a64_str)
[[nodiscard]] constexpr u64 HashStr64(StrView text) noexcept {
    return Fnv1a64Str(text);
}

// 1. Interned / Hashed Identifier (8 bytes, trivially copyable, O(1) compare, POD & ABI-safe)
struct StrID {
    u64 hash = 0;

    constexpr StrID() noexcept = default;
    constexpr explicit StrID(u64 raw) noexcept : hash(raw) {}
    constexpr explicit StrID(StrView text) noexcept : hash(text.empty() ? 0 : HashStr64(text)) {}

    [[nodiscard]] constexpr bool empty() const noexcept { return hash == 0; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return hash != 0; }
    constexpr auto operator<=>(const StrID&) const noexcept = default;
};

static_assert(sizeof(StrID) == kExpected64BitBytes && std::is_trivially_copyable_v<StrID>);

inline namespace literals {
[[nodiscard]] constexpr StrID operator""_id(cstr text, usize len) noexcept {
    return StrID{StrView{text, len}};
}
} // namespace literals

// 3. Inline fixed-capacity UTF-8 string (zero heap allocation for short names/labels)
template <usize Capacity> class SmallStr {
    static_assert(Capacity >= 1, "SmallStr capacity must hold at least 1 byte");

public:
    constexpr SmallStr() noexcept = default;

    constexpr explicit SmallStr(StrView text) noexcept { (void)Assign(text); }

    constexpr bool Assign(StrView text) noexcept {
        if (text.size() > Capacity) return false;
        m_size = static_cast<u32>(text.size());
        for (usize i = 0; i < text.size(); ++i) m_buf[i] = text[i];
        m_buf[m_size] = '\0';
        return true;
    }

    constexpr bool Append(StrView text) noexcept {
        if (text.size() > Capacity || m_size > Capacity - text.size()) return false;
        for (usize i = 0; i < text.size(); ++i) m_buf[m_size + i] = text[i];
        m_size += static_cast<u32>(text.size());
        m_buf[m_size] = '\0';
        return true;
    }

    constexpr void clear() noexcept {
        m_size = 0;
        m_buf[0] = '\0';
    }

    [[nodiscard]] constexpr cstr CStr() const noexcept { return m_buf.data(); }
    [[nodiscard]] constexpr const c8* data() const noexcept { return m_buf.data(); }
    [[nodiscard]] constexpr usize size() const noexcept { return m_size; }
    [[nodiscard]] constexpr usize capacity() const noexcept { return Capacity; }
    [[nodiscard]] constexpr bool empty() const noexcept { return m_size == 0; }
    [[nodiscard]] constexpr StrView View() const noexcept { return {m_buf.data(), m_size}; }
    [[nodiscard]] constexpr ZStrView Zview() const noexcept { return {m_buf.data(), m_size}; }
    constexpr operator StrView() const noexcept { return View(); }

    [[nodiscard]] constexpr bool operator==(const SmallStr& rhs) const noexcept { return View() == rhs.View(); }
    [[nodiscard]] constexpr bool operator==(StrView rhs) const noexcept { return View() == rhs; }

private:
    std::array<c8, Capacity + 1> m_buf{};
    u32 m_size = 0;
};

// 4. Stable localized display text handle
struct TextID {
    u64 value = 0;

    [[nodiscard]] constexpr bool Valid() const noexcept { return value != 0; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return Valid(); }
    constexpr auto operator<=>(const TextID&) const noexcept = default;
};

static_assert(sizeof(TextID) == kExpected64BitBytes && std::is_trivially_copyable_v<TextID>);

// Concrete thread-safe string interner backed by a contiguous VirtualArena (zero-vtable concrete type).
class StringInterner {
public:
    static constexpr usize kDefaultReserveBytes = usize{64} * kBytesPerMiB;

    explicit StringInterner(usize reserve_bytes = kDefaultReserveBytes);
    ~StringInterner();

    StringInterner(const StringInterner&) = delete;
    StringInterner& operator=(const StringInterner&) = delete;

    // Interns UTF-8 text into engine-owned permanent arena and returns its canonical StrID.
    StrID Intern(StrView text);
    // Reverse-resolves StrID for inspector, serialization, and logs; empty if unknown/stripped.
    [[nodiscard]] ZStrView Resolve(StrID id) const noexcept;
    [[nodiscard]] usize Count() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

static_assert(!std::is_polymorphic_v<StringInterner>, "StringInterner must remain a zero-vtable concrete type");

// Process-wide singleton interner owned by libengine_base.
[[nodiscard]] StringInterner& GlobalInterner() noexcept;

// Concrete UTF-8 ASCII character and slice helpers (locale-independent).
[[nodiscard]] constexpr bool IsAsciiSpace(c8 ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\v' || ch == '\f' || ch == '\r';
}

[[nodiscard]] constexpr bool IsAsciiDigit(c8 ch) noexcept {
    return ch >= '0' && ch <= '9';
}

[[nodiscard]] constexpr bool IsAsciiAlpha(c8 ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

[[nodiscard]] constexpr bool IsAsciiHex(c8 ch) noexcept {
    return IsAsciiDigit(ch) || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}

[[nodiscard]] constexpr c8 ToLowerAscii(c8 ch) noexcept {
    return (ch >= 'A' && ch <= 'Z') ? static_cast<c8>(ch + ('a' - 'A')) : ch;
}

[[nodiscard]] constexpr c8 ToUpperAscii(c8 ch) noexcept {
    return (ch >= 'a' && ch <= 'z') ? static_cast<c8>(ch - ('a' - 'A')) : ch;
}

[[nodiscard]] inline Str ToLowerAscii(StrView text) {
    Str out;
    out.reserve(text.size());
    for (const c8 ch : text) out.push_back(ToLowerAscii(ch));
    return out;
}

[[nodiscard]] inline Str ToUpperAscii(StrView text) {
    Str out;
    out.reserve(text.size());
    for (const c8 ch : text) out.push_back(ToUpperAscii(ch));
    return out;
}

[[nodiscard]] constexpr StrView TrimAscii(StrView text) noexcept {
    while (!text.empty() && IsAsciiSpace(text.front())) text.remove_prefix(1u);
    while (!text.empty() && IsAsciiSpace(text.back())) text.remove_suffix(1u);
    return text;
}

[[nodiscard]] constexpr bool EqualsIgnoreCaseAscii(StrView lhs, StrView rhs) noexcept {
    if (lhs.size() != rhs.size()) return false;
    for (usize i = 0u; i < lhs.size(); ++i) {
        if (ToLowerAscii(lhs[i]) != ToLowerAscii(rhs[i])) return false;
    }
    return true;
}

template <std::integral T>
    requires(!std::same_as<std::remove_cv_t<T>, bool>)
inline void AppendInt(Str& out, T value, int base = 10) {
    c8 buf[64];
    const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), value, base);
    if (ec == std::errc{}) out.append(buf, ptr);
}

template <std::integral T>
    requires(!std::same_as<std::remove_cv_t<T>, bool>)
[[nodiscard]] inline Str IntToStr(T value, int base = 10) {
    Str out;
    AppendInt(out, value, base);
    return out;
}

template <std::floating_point T> inline void AppendFloat(Str& out, T value, int precision = -1) {
    c8 buf[64];
    const auto res = precision > 0 ? std::to_chars(buf, buf + sizeof(buf), value, std::chars_format::general, precision)
                                   : std::to_chars(buf, buf + sizeof(buf), value);
    if (res.ec == std::errc{}) out.append(buf, res.ptr);
}

} // namespace core

template <> struct std::hash<core::StrID> {
    [[nodiscard]] constexpr usize operator()(core::StrID id) const noexcept { return static_cast<usize>(id.hash); }
};

template <> struct std::hash<core::TextID> {
    [[nodiscard]] constexpr usize operator()(core::TextID id) const noexcept { return static_cast<usize>(id.value); }
};
