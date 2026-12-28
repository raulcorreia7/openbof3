#pragma once

#include <bof3/assets/schema/cooked_content.hpp>
#include <engine/core/bytes.hpp>

#include <algorithm>
#include <bit>
#include <vector>

namespace bof3::internal {

using ::core::AppendLe;
using ::core::ByteReader;

inline constexpr u32 kMaxReasonableCount = 16u * 1024u * 1024u;
inline constexpr u32 kMaxReasonableBytes = 64u * 1024u * 1024u;
inline constexpr usize kMaxCumulativeAllocBytes = 128u * 1024u * 1024u;
inline constexpr u32 kMaxSparseTableSlots = 65536u;

struct CookedReader {
    ByteReader wire;
    usize alloc_used = 0u;
    usize alloc_budget = kMaxCumulativeAllocBytes;

    explicit CookedReader(ByteSpan bytes, usize budget = kMaxCumulativeAllocBytes) noexcept
        : wire(bytes), alloc_budget(budget) {}

    [[nodiscard]] usize Position() const noexcept { return wire.Position(); }
    [[nodiscard]] usize Remaining() const noexcept { return wire.Remaining(); }

    template <std::unsigned_integral T> [[nodiscard]] Opt<T> Le() noexcept { return wire.Le<T>(); }

    [[nodiscard]] Opt<ByteSpan> Take(usize count) noexcept { return wire.Take(count); }

    [[nodiscard]] bool ReserveAlloc(usize bytes) noexcept {
        if (bytes > alloc_budget || alloc_used > alloc_budget - bytes) return false;
        alloc_used += bytes;
        return true;
    }
};

inline void WriteU8(std::vector<byte>& out, u8 v) {
    out.push_back(static_cast<byte>(v));
}

inline void WriteBool(std::vector<byte>& out, bool v) {
    WriteU8(out, v ? 1u : 0u);
}

inline void WriteF32(std::vector<byte>& out, f32 v) {
    AppendLe<u32>(out, std::bit_cast<u32>(v));
}

inline void WriteF64(std::vector<byte>& out, f64 v) {
    AppendLe<u64>(out, std::bit_cast<u64>(v));
}

inline void WriteI32(std::vector<byte>& out, i32 v) {
    AppendLe<u32>(out, static_cast<u32>(v));
}

inline void WriteVec2(std::vector<byte>& out, Vec2 v) {
    WriteF32(out, v.x);
    WriteF32(out, v.y);
}

inline void WriteVec3(std::vector<byte>& out, Vec3 v) {
    WriteF32(out, v.x);
    WriteF32(out, v.y);
    WriteF32(out, v.z);
}

inline void WriteVec4(std::vector<byte>& out, Vec4 v) {
    WriteF32(out, v.x);
    WriteF32(out, v.y);
    WriteF32(out, v.z);
    WriteF32(out, v.w);
}

inline void WriteBytes(std::vector<byte>& out, ByteSpan data) {
    AppendLe<u32>(out, static_cast<u32>(data.size()));
    out.insert(out.end(), data.begin(), data.end());
}

inline void WriteU8Vec(std::vector<byte>& out, Span<const u8> data) {
    AppendLe<u32>(out, static_cast<u32>(data.size()));
    for (const u8 b : data) out.push_back(static_cast<byte>(b));
}

inline void WriteStr(std::vector<byte>& out, StrView s) {
    AppendLe<u32>(out, static_cast<u32>(s.size()));
    const auto* raw = reinterpret_cast<const byte*>(s.data());
    out.insert(out.end(), raw, raw + s.size());
}

inline void WriteU16Vec(std::vector<byte>& out, Span<const u16> vals) {
    AppendLe<u32>(out, static_cast<u32>(vals.size()));
    for (const u16 v : vals) AppendLe<u16>(out, v);
}

inline void WriteU32Vec(std::vector<byte>& out, Span<const u32> vals) {
    AppendLe<u32>(out, static_cast<u32>(vals.size()));
    for (const u32 v : vals) AppendLe<u32>(out, v);
}

inline void WriteStrVec(std::vector<byte>& out, Span<const Str> vals) {
    AppendLe<u32>(out, static_cast<u32>(vals.size()));
    for (const Str& s : vals) WriteStr(out, s);
}

inline void WriteOptUsize(std::vector<byte>& out, const Opt<usize>& v) {
    WriteBool(out, v.has_value());
    if (v) AppendLe<u64>(out, static_cast<u64>(*v));
}

template <class T>
inline bool ReadCount(CookedReader& r, u32& out, u32 limit = kMaxReasonableCount,
                      usize min_wire_bytes_per_elem = 1u) noexcept {
    const auto v = r.Le<u32>();
    if (!v || *v > limit) return false;
    const u64 count = *v;
    if (min_wire_bytes_per_elem > 0u) {
        const u64 max_wire_items = static_cast<u64>(r.Remaining()) / static_cast<u64>(min_wire_bytes_per_elem);
        if (count > max_wire_items) return false;
    }
    constexpr u64 elem_size = sizeof(T) > 0u ? static_cast<u64>(sizeof(T)) : 1u;
    if (count > static_cast<u64>(r.alloc_budget) / elem_size) return false;
    if (!r.ReserveAlloc(static_cast<usize>(count * elem_size))) return false;
    out = *v;
    return true;
}

inline bool ReadU8(CookedReader& r, u8& out) noexcept {
    const auto v = r.Le<u8>();
    if (!v) return false;
    out = *v;
    return true;
}

inline bool ReadU16(CookedReader& r, u16& out) noexcept {
    const auto v = r.Le<u16>();
    if (!v) return false;
    out = *v;
    return true;
}

inline bool ReadU32(CookedReader& r, u32& out) noexcept {
    const auto v = r.Le<u32>();
    if (!v) return false;
    out = *v;
    return true;
}

inline bool ReadU64(CookedReader& r, u64& out) noexcept {
    const auto v = r.Le<u64>();
    if (!v) return false;
    out = *v;
    return true;
}

inline bool ReadI32(CookedReader& r, i32& out) noexcept {
    u32 raw = 0u;
    if (!ReadU32(r, raw)) return false;
    out = static_cast<i32>(raw);
    return true;
}

inline bool ReadBool(CookedReader& r, bool& out) noexcept {
    u8 raw = 0u;
    if (!ReadU8(r, raw) || raw > 1u) return false;
    out = raw != 0u;
    return true;
}

inline bool ReadF32(CookedReader& r, f32& out) noexcept {
    u32 raw = 0u;
    if (!ReadU32(r, raw)) return false;
    out = std::bit_cast<f32>(raw);
    return true;
}

inline bool ReadF64(CookedReader& r, f64& out) noexcept {
    u64 raw = 0u;
    if (!ReadU64(r, raw)) return false;
    out = std::bit_cast<f64>(raw);
    return true;
}

inline bool ReadVec2(CookedReader& r, Vec2& out) noexcept {
    return ReadF32(r, out.x) && ReadF32(r, out.y);
}

inline bool ReadVec3(CookedReader& r, Vec3& out) noexcept {
    return ReadF32(r, out.x) && ReadF32(r, out.y) && ReadF32(r, out.z);
}

inline bool ReadVec4(CookedReader& r, Vec4& out) noexcept {
    return ReadF32(r, out.x) && ReadF32(r, out.y) && ReadF32(r, out.z) && ReadF32(r, out.w);
}

inline bool ReadBytes(CookedReader& r, std::vector<byte>& out) {
    u32 n = 0u;
    if (!ReadCount<byte>(r, n, kMaxReasonableBytes, 1u)) return false;
    const auto slice = r.Take(n);
    if (!slice) return false;
    out.assign(slice->begin(), slice->end());
    return true;
}

inline bool ReadU8Vec(CookedReader& r, std::vector<u8>& out) {
    u32 n = 0u;
    if (!ReadCount<u8>(r, n, kMaxReasonableBytes, 1u)) return false;
    const auto slice = r.Take(n);
    if (!slice) return false;
    out.resize(n);
    for (u32 i = 0u; i < n; ++i) out[i] = static_cast<u8>((*slice)[i]);
    return true;
}

inline bool ReadStr(CookedReader& r, Str& out) {
    u32 n = 0u;
    if (!ReadCount<char>(r, n, kMaxReasonableBytes, 1u)) return false;
    const auto slice = r.Take(n);
    if (!slice) return false;
    out.assign(reinterpret_cast<const char*>(slice->data()), slice->size());
    return true;
}

inline bool ReadU16Vec(CookedReader& r, std::vector<u16>& out) {
    u32 n = 0u;
    if (!ReadCount<u16>(r, n, kMaxReasonableCount, sizeof(u16))) return false;
    out.resize(n);
    for (u16& v : out) {
        if (!ReadU16(r, v)) return false;
    }
    return true;
}

inline bool ReadU32Vec(CookedReader& r, std::vector<u32>& out) {
    u32 n = 0u;
    if (!ReadCount<u32>(r, n, kMaxReasonableCount, sizeof(u32))) return false;
    out.resize(n);
    for (u32& v : out) {
        if (!ReadU32(r, v)) return false;
    }
    return true;
}

inline bool ReadStrVec(CookedReader& r, std::vector<Str>& out) {
    u32 n = 0u;
    if (!ReadCount<Str>(r, n, kMaxReasonableCount, sizeof(u32))) return false;
    out.resize(n);
    for (Str& s : out) {
        if (!ReadStr(r, s)) return false;
    }
    return true;
}

inline bool ReadOptUsize(CookedReader& r, Opt<usize>& out) noexcept {
    bool has = false;
    if (!ReadBool(r, has)) return false;
    if (!has) {
        out.reset();
        return true;
    }
    u64 v = 0u;
    if (!ReadU64(r, v)) return false;
    out = static_cast<usize>(v);
    return true;
}

template <class T, class ReadItemFn>
inline bool ReadVec(CookedReader& r, std::vector<T>& out, ReadItemFn fn, usize min_wire_bytes_per_elem = 1u) {
    u32 n = 0u;
    if (!ReadCount<T>(r, n, kMaxReasonableCount, min_wire_bytes_per_elem)) return false;
    out.resize(n);
    return std::ranges::all_of(out, [&](T& item) { return fn(r, item); });
}

void WriteRenderImage(std::vector<byte>& out, const sim::RenderImage& img);
bool ReadRenderImage(CookedReader& r, sim::RenderImage& img);
void WriteClip(std::vector<byte>& out, const BattleClip& clip);
bool ReadClip(CookedReader& r, BattleClip& clip);
void WriteEnemy(std::vector<byte>& out, const Enemy& e);
bool ReadEnemy(CookedReader& r, Enemy& e);

} // namespace bof3::internal
