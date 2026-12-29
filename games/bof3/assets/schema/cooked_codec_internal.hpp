#pragma once

#include <bof3/assets/schema/cooked_content.hpp>
#include <bof3/assets/schema/serde.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <type_traits>
#include <vector>

namespace bof3::internal {

inline constexpr u32 kMaxReasonableCount = 16u * 1024u * 1024u;
inline constexpr u32 kMaxReasonableBytes = 64u * 1024u * 1024u;
inline constexpr usize kMaxCumulativeAllocBytes = 128u * 1024u * 1024u;
inline constexpr u32 kMaxSparseTableSlots = 65536u;

struct CookedWriter {
    static constexpr bool kIsReading = false;
    serde::BinaryWriter bw;

    explicit CookedWriter(std::vector<byte>& out) noexcept : bw{out} {}

    [[nodiscard]] bool Ok() const noexcept { return true; }

    template <typename T>
        requires(std::is_integral_v<T> || std::is_enum_v<T> || std::is_floating_point_v<T>)
    void Scalar(T value) {
        bw.Scalar(value);
    }

    void String(StrView s) { bw.String(s); }

    void Bytes(ByteSpan data) {
        bw.Scalar(static_cast<u32>(data.size()));
        bw.Bytes(data);
    }

    void U8Vec(Span<const u8> data) {
        bw.Scalar(static_cast<u32>(data.size()));
        bw.Bytes(ByteSpan{reinterpret_cast<const byte*>(data.data()), data.size()});
    }

    template <typename T> void ScalarVec(Span<const T> vals) {
        bw.Scalar(static_cast<u32>(vals.size()));
        for (const T v : vals) bw.Scalar(v);
    }

    void StrVec(Span<const Str> vals) {
        bw.Scalar(static_cast<u32>(vals.size()));
        for (const Str& s : vals) bw.String(s);
    }

    template <typename T> void OptScalar(const Opt<T>& v) {
        bw.Scalar(v.has_value());
        if (v) bw.Scalar(*v);
    }

    void OptUsize(const Opt<usize>& v) {
        bw.Scalar(v.has_value());
        if (v) bw.Scalar(static_cast<u64>(*v));
    }

    void UsizeAsU64(usize v) { bw.Scalar(static_cast<u64>(v)); }

    void Vec2Val(Vec2 v) {
        bw.Scalar(v.x);
        bw.Scalar(v.y);
    }

    void Vec3Val(Vec3 v) {
        bw.Scalar(v.x);
        bw.Scalar(v.y);
        bw.Scalar(v.z);
    }

    void Vec4Val(Vec4 v) {
        bw.Scalar(v.x);
        bw.Scalar(v.y);
        bw.Scalar(v.z);
        bw.Scalar(v.w);
    }

    void CornerArray(const std::array<f32, kQuadCornerCount>& arr) {
        for (const f32 v : arr) bw.Scalar(v);
    }

    template <class VecT, class ItemFn> void Vec(const VecT& items, ItemFn&& fn, usize /*min_wire_bytes*/ = 1u) {
        bw.Scalar(static_cast<u32>(items.size()));
        for (const auto& item : items) fn(*this, item);
    }

    template <typename T> void One(const T& v) {
        if constexpr (std::is_same_v<T, Str>) {
            String(v);
        } else if constexpr (std::is_same_v<T, Vec2>) {
            Vec2Val(v);
        } else if constexpr (std::is_same_v<T, Vec3>) {
            Vec3Val(v);
        } else if constexpr (std::is_same_v<T, Vec4>) {
            Vec4Val(v);
        } else if constexpr (std::is_same_v<T, std::array<f32, kQuadCornerCount>>) {
            CornerArray(v);
        } else if constexpr (std::is_same_v<T, Opt<usize>>) {
            OptUsize(v);
        } else if constexpr (std::is_same_v<T, Opt<u32>>) {
            OptScalar(v);
        } else if constexpr (std::is_same_v<T, std::vector<byte>>) {
            Bytes(v);
        } else if constexpr (std::is_same_v<T, std::vector<u8>>) {
            U8Vec(v);
        } else if constexpr (std::is_same_v<T, std::vector<u16>>) {
            ScalarVec<u16>(v);
        } else if constexpr (std::is_same_v<T, std::vector<u32>>) {
            ScalarVec<u32>(v);
        } else if constexpr (std::is_same_v<T, std::vector<Str>>) {
            StrVec(v);
        } else {
            Scalar(v);
        }
    }

    template <typename... Ts> bool operator()(const Ts&... values) {
        (One(values), ...);
        return true;
    }
};

struct CookedReader {
    static constexpr bool kIsReading = true;
    serde::BinaryReader br;
    usize alloc_used = 0u;
    usize alloc_budget = kMaxCumulativeAllocBytes;

    explicit CookedReader(ByteSpan bytes, usize budget = kMaxCumulativeAllocBytes) noexcept
        : br{bytes, 0u, true}, alloc_budget(budget) {}

    [[nodiscard]] bool Ok() const noexcept { return br.ok; }
    [[nodiscard]] usize Remaining() const noexcept { return br.in.size() - br.pos; }

    [[nodiscard]] bool ReserveAlloc(usize bytes) noexcept {
        if (!br.ok || bytes > alloc_budget || alloc_used > alloc_budget - bytes) {
            br.ok = false;
            return false;
        }
        alloc_used += bytes;
        return true;
    }

    template <class T>
    [[nodiscard]] bool ReadCount(u32& out, u32 limit = kMaxReasonableCount,
                                 usize min_wire_bytes_per_elem = 1u) noexcept {
        u32 v = 0u;
        if (!br.Scalar(v) || v > limit) {
            br.ok = false;
            return false;
        }
        const u64 count = v;
        if (min_wire_bytes_per_elem > 0u) {
            const u64 max_wire_items = static_cast<u64>(Remaining()) / static_cast<u64>(min_wire_bytes_per_elem);
            if (count > max_wire_items) {
                br.ok = false;
                return false;
            }
        }
        constexpr u64 elem_size = sizeof(T) > 0u ? static_cast<u64>(sizeof(T)) : 1u;
        if (count > static_cast<u64>(alloc_budget) / elem_size ||
            !ReserveAlloc(static_cast<usize>(count * elem_size))) {
            br.ok = false;
            return false;
        }
        out = v;
        return true;
    }

    template <typename T>
        requires(std::is_integral_v<T> || std::is_enum_v<T> || std::is_floating_point_v<T>)
    bool Scalar(T& value) noexcept {
        return br.Scalar(value);
    }

    bool String(Str& out) {
        u32 n = 0u;
        if (!ReadCount<char>(n, kMaxReasonableBytes, 1u) || !br.Require(n)) return false;
        out.assign(reinterpret_cast<const char*>(br.in.data() + br.pos), n);
        br.pos += n;
        return true;
    }

    bool Bytes(std::vector<byte>& out) {
        u32 n = 0u;
        if (!ReadCount<byte>(n, kMaxReasonableBytes, 1u)) return false;
        out.resize(n);
        return br.Bytes(out.data(), n);
    }

    bool U8Vec(std::vector<u8>& out) {
        u32 n = 0u;
        if (!ReadCount<u8>(n, kMaxReasonableBytes, 1u) || !br.Require(n)) return false;
        out.resize(n);
        if (n > 0u) std::memcpy(out.data(), br.in.data() + br.pos, n);
        br.pos += n;
        return true;
    }

    template <typename T> bool ScalarVec(std::vector<T>& out) {
        u32 n = 0u;
        if (!ReadCount<T>(n, kMaxReasonableCount, sizeof(T))) return false;
        out.resize(n);
        for (T& v : out) {
            if (!Scalar(v)) return false;
        }
        return true;
    }

    bool StrVec(std::vector<Str>& out) {
        u32 n = 0u;
        if (!ReadCount<Str>(n, kMaxReasonableCount, sizeof(u32))) return false;
        out.resize(n);
        for (Str& s : out) {
            if (!String(s)) return false;
        }
        return true;
    }

    template <typename T> bool OptScalar(Opt<T>& out) noexcept {
        bool has = false;
        if (!Scalar(has)) return false;
        if (!has) {
            out.reset();
            return true;
        }
        T v{};
        if (!Scalar(v)) return false;
        out = v;
        return true;
    }

    bool OptUsize(Opt<usize>& out) noexcept {
        Opt<u64> raw;
        if (!OptScalar(raw)) return false;
        if (raw) {
            out = static_cast<usize>(*raw);
        } else {
            out.reset();
        }
        return true;
    }

    bool UsizeAsU64(usize& out) noexcept {
        u64 raw = 0u;
        if (!Scalar(raw)) return false;
        out = static_cast<usize>(raw);
        return true;
    }

    bool Vec2Val(Vec2& v) noexcept { return Scalar(v.x) && Scalar(v.y); }
    bool Vec3Val(Vec3& v) noexcept { return Scalar(v.x) && Scalar(v.y) && Scalar(v.z); }
    bool Vec4Val(Vec4& v) noexcept { return Scalar(v.x) && Scalar(v.y) && Scalar(v.z) && Scalar(v.w); }

    bool CornerArray(std::array<f32, kQuadCornerCount>& arr) noexcept {
        for (f32& v : arr) {
            if (!Scalar(v)) return false;
        }
        return true;
    }

    template <class T, class ItemFn> bool Vec(std::vector<T>& items, ItemFn&& fn, usize min_wire_bytes = 1u) {
        u32 n = 0u;
        if (!ReadCount<T>(n, kMaxReasonableCount, min_wire_bytes)) return false;
        items.resize(n);
        return std::ranges::all_of(items, [&](T& item) {
            fn(*this, item);
            return Ok();
        });
    }

    template <typename T> bool One(T& v) {
        if (!br.ok) return false;
        if constexpr (std::is_same_v<T, Str>) {
            return String(v);
        } else if constexpr (std::is_same_v<T, Vec2>) {
            return Vec2Val(v);
        } else if constexpr (std::is_same_v<T, Vec3>) {
            return Vec3Val(v);
        } else if constexpr (std::is_same_v<T, Vec4>) {
            return Vec4Val(v);
        } else if constexpr (std::is_same_v<T, std::array<f32, kQuadCornerCount>>) {
            return CornerArray(v);
        } else if constexpr (std::is_same_v<T, Opt<usize>>) {
            return OptUsize(v);
        } else if constexpr (std::is_same_v<T, Opt<u32>>) {
            return OptScalar(v);
        } else if constexpr (std::is_same_v<T, std::vector<byte>>) {
            return Bytes(v);
        } else if constexpr (std::is_same_v<T, std::vector<u8>>) {
            return U8Vec(v);
        } else if constexpr (std::is_same_v<T, std::vector<u16>>) {
            return ScalarVec<u16>(v);
        } else if constexpr (std::is_same_v<T, std::vector<u32>>) {
            return ScalarVec<u32>(v);
        } else if constexpr (std::is_same_v<T, std::vector<Str>>) {
            return StrVec(v);
        } else {
            return Scalar(v);
        }
    }

    template <typename... Ts> bool operator()(Ts&... values) { return (One(values) && ...); }
};

void WriteRenderImage(CookedWriter& w, const sim::RenderImage& img);
bool ReadRenderImage(CookedReader& r, sim::RenderImage& img);
void WriteClip(CookedWriter& w, const BattleClip& clip);
bool ReadClip(CookedReader& r, BattleClip& clip);
void WriteEnemy(CookedWriter& w, const Enemy& e);
bool ReadEnemy(CookedReader& r, Enemy& e);

inline void ArchiveRenderImage(CookedWriter& w, const sim::RenderImage& img) {
    WriteRenderImage(w, img);
}
inline void ArchiveRenderImage(CookedReader& r, sim::RenderImage& img) {
    (void)ReadRenderImage(r, img);
}
inline void ArchiveClip(CookedWriter& w, const BattleClip& clip) {
    WriteClip(w, clip);
}
inline void ArchiveClip(CookedReader& r, BattleClip& clip) {
    (void)ReadClip(r, clip);
}
inline void ArchiveEnemy(CookedWriter& w, const Enemy& e) {
    WriteEnemy(w, e);
}
inline void ArchiveEnemy(CookedReader& r, Enemy& e) {
    (void)ReadEnemy(r, e);
}

} // namespace bof3::internal
