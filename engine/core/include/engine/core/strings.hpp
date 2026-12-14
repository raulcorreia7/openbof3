#pragma once

// Normative C++23 4-tier UTF-8 game string contract.
//   1. StrId                   - 8-byte compile-time hashed/interned identifier
//   2. StrView / ZStrView      - non-owning UTF-8 slice (+ guaranteed NUL-terminated view for C interop)
//   3. SmallStr<N> / ArenaStr / Str - inline, arena-backed, or heap-owned mutable UTF-8 strings
//   4. TextId                  - stable localized display text key

#include <engine/core/types.hpp>

#include <array>
#include <compare>
#include <cstring>
#include <functional>
#include <memory>
#include <memory_resource>
#include <string>
#include <string_view>
#include <type_traits>

namespace engine::core {

using namespace engine::types;

// Non-owning UTF-8 slice
using StrView = std::string_view;

// Owned mutable UTF-8 strings
using Str = std::string;
using ArenaStr = std::pmr::string;

// Guaranteed NUL-terminated non-owning UTF-8 view (zero-copy C interop)
class ZStrView {
public:
    constexpr ZStrView() noexcept = default;

    template <usize N>
    constexpr ZStrView(const c8 (&literal)[N]) noexcept : data_(literal), size_(N > 0 ? N - 1 : 0) {}

    constexpr ZStrView(cstr nul_terminated, usize length) noexcept
        : data_(nul_terminated ? nul_terminated : ""), size_(nul_terminated ? length : 0) {}

    constexpr explicit ZStrView(cstr nul_terminated) noexcept
        : data_(nul_terminated ? nul_terminated : ""),
          size_(nul_terminated ? std::char_traits<c8>::length(nul_terminated) : 0) {}

    ZStrView(const Str& s) noexcept : data_(s.c_str()), size_(s.size()) {}
    ZStrView(const ArenaStr& s) noexcept : data_(s.c_str()), size_(s.size()) {}

    [[nodiscard]] constexpr cstr c_str() const noexcept { return data_; }
    [[nodiscard]] constexpr const c8* data() const noexcept { return data_; }
    [[nodiscard]] constexpr usize size() const noexcept { return size_; }
    [[nodiscard]] constexpr bool empty() const noexcept { return size_ == 0; }
    [[nodiscard]] constexpr StrView view() const noexcept { return {data_, size_}; }
    constexpr operator StrView() const noexcept { return view(); }

    [[nodiscard]] constexpr bool operator==(StrView rhs) const noexcept { return view() == rhs; }

private:
    cstr data_ = "";
    usize size_ = 0;
};

// Compile-time 64-bit FNV-1a hash (canonical deterministic ID across platforms & shared libraries)
[[nodiscard]] constexpr u64 hash_str64(StrView text) noexcept {
    u64 h = 14695981039346656037ULL;
    for (c8 ch : text) {
        h ^= static_cast<u8>(ch);
        h *= 1099511628211ULL;
    }
    return h;
}

// 1. Interned / Hashed Identifier (8 bytes, trivially copyable, O(1) compare, POD & ABI-safe)
struct StrId {
    u64 hash = 0;

    constexpr StrId() noexcept = default;
    constexpr explicit StrId(u64 raw) noexcept : hash(raw) {}
    constexpr explicit StrId(StrView text) noexcept : hash(text.empty() ? 0 : hash_str64(text)) {}

    [[nodiscard]] constexpr bool empty() const noexcept { return hash == 0; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return hash != 0; }
    constexpr auto operator<=>(const StrId&) const noexcept = default;
};

static_assert(sizeof(StrId) == 8 && std::is_trivially_copyable_v<StrId>);

inline namespace literals {
[[nodiscard]] constexpr StrId operator""_id(cstr text, usize len) noexcept {
    return StrId{StrView{text, len}};
}
} // namespace literals

// 3. Inline fixed-capacity UTF-8 string (zero heap allocation for short names/labels)
template <usize Capacity>
class SmallStr {
    static_assert(Capacity >= 1, "SmallStr capacity must hold at least 1 byte");

public:
    constexpr SmallStr() noexcept = default;

    constexpr explicit SmallStr(StrView text) noexcept { (void)assign(text); }

    constexpr bool assign(StrView text) noexcept {
        if (text.size() > Capacity) return false;
        size_ = static_cast<u32>(text.size());
        for (usize i = 0; i < text.size(); ++i) buf_[i] = text[i];
        buf_[size_] = '\0';
        return true;
    }

    constexpr bool append(StrView text) noexcept {
        if (text.size() > Capacity - size_) return false;
        for (usize i = 0; i < text.size(); ++i) buf_[size_ + i] = text[i];
        size_ += static_cast<u32>(text.size());
        buf_[size_] = '\0';
        return true;
    }

    constexpr void clear() noexcept {
        size_ = 0;
        buf_[0] = '\0';
    }

    [[nodiscard]] constexpr cstr c_str() const noexcept { return buf_.data(); }
    [[nodiscard]] constexpr const c8* data() const noexcept { return buf_.data(); }
    [[nodiscard]] constexpr usize size() const noexcept { return size_; }
    [[nodiscard]] constexpr usize capacity() const noexcept { return Capacity; }
    [[nodiscard]] constexpr bool empty() const noexcept { return size_ == 0; }
    [[nodiscard]] constexpr StrView view() const noexcept { return {buf_.data(), size_}; }
    [[nodiscard]] constexpr ZStrView zview() const noexcept { return {buf_.data(), size_}; }
    constexpr operator StrView() const noexcept { return view(); }

    [[nodiscard]] constexpr bool operator==(const SmallStr& rhs) const noexcept { return view() == rhs.view(); }
    [[nodiscard]] constexpr bool operator==(StrView rhs) const noexcept { return view() == rhs; }

private:
    std::array<c8, Capacity + 1> buf_{};
    u32 size_ = 0;
};

// 4. Stable localized display text handle
struct TextId {
    u64 value = 0;

    [[nodiscard]] constexpr bool valid() const noexcept { return value != 0; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return valid(); }
    constexpr auto operator<=>(const TextId&) const noexcept = default;
};

static_assert(sizeof(TextId) == 8 && std::is_trivially_copyable_v<TextId>);

// Process-wide string intern table contract (owned by libengine_core, backed by VirtualArena)
class IStringInterner {
public:
    virtual ~IStringInterner() = default;
    // Interns UTF-8 text into engine-owned permanent arena and returns its canonical StrId.
    virtual StrId intern(StrView text) = 0;
    // Reverse-resolves StrId for inspector, serialization, and logs; empty if unknown/stripped.
    [[nodiscard]] virtual ZStrView resolve(StrId id) const noexcept = 0;
};

// Concrete thread-safe string interner backed by a contiguous VirtualArena (stable NUL-terminated storage).
class StringInterner final : public IStringInterner {
public:
    explicit StringInterner(usize reserve_bytes = usize{64} * 1024 * 1024);
    ~StringInterner() override;

    StringInterner(const StringInterner&) = delete;
    StringInterner& operator=(const StringInterner&) = delete;

    StrId intern(StrView text) override;
    [[nodiscard]] ZStrView resolve(StrId id) const noexcept override;
    [[nodiscard]] usize count() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Process-wide singleton interner owned by libengine_core.
[[nodiscard]] StringInterner& global_interner() noexcept;

} // namespace engine::core

template <>
struct std::hash<engine::core::StrId> {
    [[nodiscard]] constexpr std::size_t operator()(engine::core::StrId id) const noexcept {
        return static_cast<std::size_t>(id.hash);
    }
};

template <>
struct std::hash<engine::core::TextId> {
    [[nodiscard]] constexpr std::size_t operator()(engine::core::TextId id) const noexcept {
        return static_cast<std::size_t>(id.value);
    }
};
