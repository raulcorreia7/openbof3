#pragma once

// Normative C++23 4-tier UTF-8 game string contract.
//   1. StrID                   - 8-byte compile-time hashed/interned identifier
//   2. StrView / ZStrView      - non-owning UTF-8 slice (+ guaranteed NUL-terminated view for C interop)
//   3. SmallStr<N> / Str       - inline or heap-owned mutable UTF-8 strings
//   4. TextID                  - stable localized display text key

#include <engine/core/types.hpp>

#include <array>
#include <charconv>
#include <compare>
#include <concepts>
#include <functional>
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

// Compile-time 64-bit FNV-1a hash (matches core::Fnv1a64Str without pulling bytes.hpp/hash.hpp).
[[nodiscard]] constexpr u64 HashStr64(StrView text) noexcept {
    constexpr u64 kOffsetBasis = 14695981039346656037ULL;
    constexpr u64 kPrime = 1099511628211ULL;
    u64 hash = kOffsetBasis;
    for (const c8 ch : text) {
        hash ^= static_cast<u8>(ch);
        hash *= kPrime;
    }
    return hash;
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
    Impl* m_impl = nullptr;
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

[[nodiscard]] Str ToLowerAscii(StrView text);
[[nodiscard]] Str ToUpperAscii(StrView text);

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

inline constexpr usize kSha256HexLength = 64u;

[[nodiscard]] constexpr bool IsSha256Hex(StrView text) noexcept {
    if (text.size() != kSha256HexLength) return false;
    for (const c8 ch : text) {
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) return false;
    }
    return true;
}

// Parse the whole token without trimming, accepting prefixes or narrowing a wider value.
template <std::integral T, i32 Base = 10>
    requires(!std::same_as<T, bool> && Base >= 2 && Base <= 36)
[[nodiscard]] inline Opt<T> ParseIntegerExact(StrView text) noexcept {
    if (text.empty()) return std::nullopt;
    T value{};
    const auto* end = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(text.data(), end, value, Base);
    if (ec != std::errc{} || ptr != end) return std::nullopt;
    return value;
}

struct SemVer {
    u32 major = 0u;
    u32 minor = 0u;
    u32 patch = 0u;

    [[nodiscard]] constexpr auto operator<=>(const SemVer&) const noexcept = default;
};

[[nodiscard]] inline Expected<SemVer, Str> ParseSemVer(StrView text) {
    text = TrimAscii(text);
    const usize d1 = text.find('.');
    if (d1 == StrView::npos) return std::unexpected(Str{"semver requires major.minor[.patch]"});
    const usize d2 = text.find('.', d1 + 1u);
    if (d2 != StrView::npos && text.find('.', d2 + 1u) != StrView::npos) {
        return std::unexpected(Str{"semver requires major.minor[.patch]"});
    }
    auto parse_part = [](StrView part) -> Expected<u32, Str> {
        if (part.empty()) return std::unexpected(Str{"empty version component"});
        const auto value = ParseIntegerExact<u32>(part);
        if (!value) return std::unexpected(Str{"invalid integer in semver"});
        return *value;
    };
    auto maj = parse_part(text.substr(0u, d1));
    if (!maj) return std::unexpected(std::move(maj.error()));
    if (d2 == StrView::npos) {
        auto min = parse_part(text.substr(d1 + 1u));
        if (!min) return std::unexpected(std::move(min.error()));
        return SemVer{*maj, *min, 0u};
    }
    auto min = parse_part(text.substr(d1 + 1u, d2 - d1 - 1u));
    if (!min) return std::unexpected(std::move(min.error()));
    auto pat = parse_part(text.substr(d2 + 1u));
    if (!pat) return std::unexpected(std::move(pat.error()));
    return SemVer{*maj, *min, *pat};
}

[[nodiscard]] inline Str FormatSemVer(SemVer ver) {
    return std::to_string(ver.major) + "." + std::to_string(ver.minor) + "." + std::to_string(ver.patch);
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
