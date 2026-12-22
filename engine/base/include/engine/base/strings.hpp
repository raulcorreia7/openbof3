#pragma once

// Normative C++23 4-tier UTF-8 game string contract.
//   1. StrID                   - 8-byte compile-time hashed/interned identifier
//   2. StrView / ZStrView      - non-owning UTF-8 slice (+ guaranteed NUL-terminated view for C interop)
//   3. SmallStr<N> / ArenaStr / Str - inline, arena-backed, or heap-owned mutable UTF-8 strings
//   4. TextID                  - stable localized display text key

#include <engine/base/hash.hpp>
#include <engine/base/types.hpp>

#include <array>
#include <compare>
#include <cstring>
#include <functional>
#include <memory>
#include <memory_resource>
#include <string>
#include <string_view>
#include <type_traits>

// UTF-8 bytes. Only Str / core::ArenaStr own the storage.
using Str = std::string;
using StrView = std::string_view;

// Guaranteed NUL-terminated non-owning UTF-8 view (zero-copy C interop)
class ZStrView {
public:
    constexpr ZStrView() noexcept = default;

    template <usize N> constexpr ZStrView(const c8 (&literal)[N]) noexcept : data_(literal), size_(N > 0 ? N - 1 : 0) {}

    constexpr ZStrView(cstr nul_terminated, usize length) noexcept
        : data_(nul_terminated ? nul_terminated : ""), size_(nul_terminated ? length : 0) {}

    constexpr explicit ZStrView(cstr nul_terminated) noexcept
        : data_(nul_terminated ? nul_terminated : ""),
          size_(nul_terminated ? std::char_traits<c8>::length(nul_terminated) : 0) {}

    ZStrView(const Str& s) noexcept : data_(s.c_str()), size_(s.size()) {}
    ZStrView(const std::pmr::string& s) noexcept : data_(s.c_str()), size_(s.size()) {}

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

namespace core {

using ::Str;
using ::StrView;
using ::ZStrView;
using ArenaStr = std::pmr::string;

// Compile-time 64-bit FNV-1a hash (delegates to canonical core::fnv1a64_str)
[[nodiscard]] constexpr u64 hash_str64(StrView text) noexcept {
    return fnv1a64_str(text);
}

// 1. Interned / Hashed Identifier (8 bytes, trivially copyable, O(1) compare, POD & ABI-safe)
struct StrID {
    u64 hash = 0;

    constexpr StrID() noexcept = default;
    constexpr explicit StrID(u64 raw) noexcept : hash(raw) {}
    constexpr explicit StrID(StrView text) noexcept : hash(text.empty() ? 0 : hash_str64(text)) {}

    [[nodiscard]] constexpr bool empty() const noexcept { return hash == 0; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return hash != 0; }
    constexpr auto operator<=>(const StrID&) const noexcept = default;
};

static_assert(sizeof(StrID) == 8 && std::is_trivially_copyable_v<StrID>);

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

    constexpr explicit SmallStr(StrView text) noexcept { (void)assign(text); }

    constexpr bool assign(StrView text) noexcept {
        if (text.size() > Capacity) return false;
        size_ = static_cast<u32>(text.size());
        for (usize i = 0; i < text.size(); ++i) buf_[i] = text[i];
        buf_[size_] = '\0';
        return true;
    }

    constexpr bool append(StrView text) noexcept {
        if (text.size() > Capacity || size_ > Capacity - text.size()) return false;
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
struct TextID {
    u64 value = 0;

    [[nodiscard]] constexpr bool valid() const noexcept { return value != 0; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return valid(); }
    constexpr auto operator<=>(const TextID&) const noexcept = default;
};

static_assert(sizeof(TextID) == 8 && std::is_trivially_copyable_v<TextID>);

// Concrete thread-safe string interner backed by a contiguous VirtualArena (zero-vtable concrete type).
class StringInterner {
public:
    explicit StringInterner(usize reserve_bytes = usize{64} * 1024 * 1024);
    ~StringInterner();

    StringInterner(const StringInterner&) = delete;
    StringInterner& operator=(const StringInterner&) = delete;

    // Interns UTF-8 text into engine-owned permanent arena and returns its canonical StrID.
    StrID intern(StrView text);
    // Reverse-resolves StrID for inspector, serialization, and logs; empty if unknown/stripped.
    [[nodiscard]] ZStrView resolve(StrID id) const noexcept;
    [[nodiscard]] usize count() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

static_assert(!std::is_polymorphic_v<StringInterner>, "StringInterner must remain a zero-vtable concrete type");

// Process-wide singleton interner owned by libengine_base.
[[nodiscard]] StringInterner& global_interner() noexcept;

} // namespace core

template <> struct std::hash<core::StrID> {
    [[nodiscard]] constexpr usize operator()(core::StrID id) const noexcept { return static_cast<usize>(id.hash); }
};

template <> struct std::hash<core::TextID> {
    [[nodiscard]] constexpr usize operator()(core::TextID id) const noexcept { return static_cast<usize>(id.value); }
};
