#pragma once

// Lightweight symmetric binary and field-visitation archive helpers shared across
// cooked asset schemas, world snapshots, and scene rewind codecs.

#include <engine/core/bytes.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <bit>
#include <cstring>
#include <type_traits>
#include <vector>

namespace bof3::serde {

using ::core::byte;
using ::core::ByteSpan;
using ::core::f32;
using ::core::f64;
using ::core::i16;
using ::core::i32;
using ::core::i64;
using ::core::i8;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

struct BinaryWriter {
    static constexpr bool kIsReading = false;
    std::vector<byte>& out;

    void Bytes(ByteSpan data) { out.insert(out.end(), data.begin(), data.end()); }

    template <typename T>
        requires(std::is_trivially_copyable_v<T> && (std::is_integral_v<T> || std::is_enum_v<T>))
    void Scalar(T value) {
        if constexpr (std::is_enum_v<T>) {
            Scalar(static_cast<std::underlying_type_t<T>>(value));
        } else if constexpr (std::is_same_v<T, bool>) {
            out.push_back(byte{static_cast<u8>(value ? 1u : 0u)});
        } else if constexpr (std::is_signed_v<T>) {
            ::core::AppendLe(out, static_cast<std::make_unsigned_t<T>>(value));
        } else {
            ::core::AppendLe(out, value);
        }
    }

    void Scalar(f32 value) { Scalar(std::bit_cast<u32>(value)); }
    void Scalar(f64 value) { Scalar(std::bit_cast<u64>(value)); }

    void String(StrView s) {
        Scalar(static_cast<u32>(s.size()));
        const auto* ptr = reinterpret_cast<const byte*>(s.data());
        Bytes(ByteSpan{ptr, s.size()});
    }

    template <typename T> void Field(const char*, const T& value) {
        if constexpr (std::is_same_v<T, Str>) {
            String(value);
        } else if constexpr (std::is_integral_v<T> || std::is_enum_v<T> || std::is_floating_point_v<T>) {
            Scalar(value);
        } else {
            VisitFields(*this, const_cast<T&>(value));
        }
    }
};

struct BinaryReader {
    static constexpr bool kIsReading = true;
    ByteSpan in{};
    usize pos = 0u;
    bool ok = true;

    [[nodiscard]] bool Require(usize count) noexcept {
        if (!ok || count > in.size() - pos) {
            ok = false;
            return false;
        }
        return true;
    }

    bool Bytes(byte* dst, usize count) noexcept {
        if (!Require(count)) return false;
        if (count > 0u) std::memcpy(dst, in.data() + pos, count);
        pos += count;
        return true;
    }

    template <typename T>
        requires(std::is_trivially_copyable_v<T> && (std::is_integral_v<T> || std::is_enum_v<T>))
    bool Scalar(T& value) noexcept {
        if constexpr (std::is_enum_v<T>) {
            std::underlying_type_t<T> raw{};
            if (!Scalar(raw)) return false;
            value = static_cast<T>(raw);
            return true;
        } else if constexpr (std::is_same_v<T, bool>) {
            u8 b = 0u;
            if (!Scalar(b) || b > 1u) {
                ok = false;
                return false;
            }
            value = (b != 0u);
            return true;
        } else if constexpr (std::is_signed_v<T>) {
            std::make_unsigned_t<T> raw{};
            if (!Scalar(raw)) return false;
            value = static_cast<T>(raw);
            return true;
        } else {
            if (!Require(sizeof(T))) return false;
            value = ::core::LoadLe<T>(in.data() + pos);
            pos += sizeof(T);
            return true;
        }
    }

    bool Scalar(f32& value) noexcept {
        u32 bits = 0u;
        if (!Scalar(bits)) return false;
        value = std::bit_cast<f32>(bits);
        return true;
    }

    bool Scalar(f64& value) noexcept {
        u64 bits = 0u;
        if (!Scalar(bits)) return false;
        value = std::bit_cast<f64>(bits);
        return true;
    }

    bool String(Str& value, usize max_len = 65536u) {
        u32 len = 0u;
        if (!Scalar(len) || len > max_len || !Require(len)) {
            ok = false;
            return false;
        }
        value.assign(reinterpret_cast<const char*>(in.data() + pos), len);
        pos += len;
        return true;
    }

    template <typename T> void Field(const char*, T& value) {
        if (!ok) return;
        if constexpr (std::is_same_v<T, Str>) {
            (void)String(value);
        } else if constexpr (std::is_integral_v<T> || std::is_enum_v<T> || std::is_floating_point_v<T>) {
            (void)Scalar(value);
        } else {
            VisitFields(*this, value);
        }
    }
};

} // namespace bof3::serde
