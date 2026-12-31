#include "compat/psyq/precision.h"

#include "compat/compat_platform.hpp"
#include "compat/psyq/_abi.h"
#include "compat/psyq/_backend.h"
#include "compat/psyq/inline_c.h" // NOLINT(misc-include-cleaner)
#include "compat/psyq/libgte.h"
#include "gpu/precision.h"

#include <array>
#include <cmath>
#include <cstring>
#include <limits>

namespace {

using psx::compat::f32;
using psx::compat::i16;
using psx::compat::i32;
using psx::compat::u16;
using psx::compat::u32;
using psx::compat::u64;
using psx::compat::uptr;
using psx::compat::usize;

constexpr unsigned kAxes = 3U;
constexpr unsigned kDepthShift = 32U;
constexpr unsigned kSxy = 12U;
constexpr f32 kCenter = 0.5F;
constexpr usize kFifoSize = 3U;
constexpr usize kTriVerts = 3U;
constexpr usize kQuadVerts = 4U;
constexpr usize kQuadLastIdx = 3U;
constexpr usize kCacheSize = 32768U;
constexpr usize kCacheMask = kCacheSize - 1U;
constexpr usize kMaxProbe = 8U;
constexpr unsigned kHashShift1 = 30U;
constexpr unsigned kHashShift2 = 27U;
constexpr unsigned kHashShift3 = 31U;
constexpr u64 kMixMul1 = 0xBF58476D1CE4E5B9ULL;
constexpr u64 kMixMul2 = 0x94D049BB133111EBULL;

struct CacheEntry {
    uptr addr = 0;
    u32 gen = 0;
    PreciseVertex vertex{};
};

psx::ProjectionHooks s_hooks;
bool s_enabled = false;
bool s_tracking = false;
std::array<PreciseVertex, kAxes + 1U> s_screen{};
std::array<PreciseVertex, kFifoSize> s_fifo{};
std::array<CacheEntry, kCacheSize> s_cache{};
u32 s_gen = 1U;

usize HashAddr(uptr addr) noexcept {
    auto h = static_cast<u64>(addr >> 2U);
    h ^= h >> kHashShift1;
    h *= kMixMul1;
    h ^= h >> kHashShift2;
    h *= kMixMul2;
    h ^= h >> kHashShift3;
    return static_cast<usize>(h) & kCacheMask;
}

bool IsStale(const CacheEntry& entry) noexcept {
    return entry.addr == 0U || (s_gen - entry.gen) > 1U;
}

void CacheVertex(const void* dst, PreciseVertex v) noexcept {
    if (!s_tracking || dst == nullptr || v.depth <= 0.0F || !std::isfinite(v.x) || !std::isfinite(v.y) ||
        !std::isfinite(v.depth)) {
        return;
    }
    v.source = 0U;
    const auto addr = reinterpret_cast<uptr>(dst);
    const usize base = HashAddr(addr);
    usize target = base;
    bool found_slot = false;
    u32 oldest_age = 0U;
    for (usize i = 0U; i < kMaxProbe; ++i) {
        const usize idx = (base + i) & kCacheMask;
        CacheEntry& entry = s_cache[idx];
        if (entry.addr == addr) {
            entry.gen = s_gen;
            entry.vertex = v;
            return;
        }
        if (!found_slot && IsStale(entry)) {
            target = idx;
            found_slot = true;
        } else if (!found_slot) {
            const u32 age = s_gen - entry.gen;
            if (age > oldest_age) {
                oldest_age = age;
                target = idx;
            }
        }
    }
    s_cache[target] = {addr, s_gen, v};
}

const PreciseVertex* LookupCachedVertex(const void* dst) noexcept {
    if (!s_tracking || dst == nullptr) {
        return nullptr;
    }
    const auto addr = reinterpret_cast<uptr>(dst);
    const usize base = HashAddr(addr);
    for (usize i = 0U; i < kMaxProbe; ++i) {
        const CacheEntry& entry = s_cache[(base + i) & kCacheMask];
        if (entry.addr == addr && (s_gen - entry.gen) <= 1U && entry.vertex.depth > 0.0F) {
            return &entry.vertex;
        }
    }
    return nullptr;
}

PreciseVertex ProjectVec(const MATRIX& matrix, const SVECTOR& v, f32 focal, f32 cx, f32 cy) noexcept {
    constexpr f32 kInvOne = 1.0F / static_cast<f32>(ONE);
    std::array<f32, kAxes> view{};
    for (unsigned j = 0U; j < kAxes; ++j) {
        const auto* row = matrix.m[j];
        const f32 rotation =
            static_cast<f32>(row[0] * v.vx) + static_cast<f32>(row[1] * v.vy) + static_cast<f32>(row[2] * v.vz);
        view[j] = static_cast<f32>(matrix.t[j]) + (rotation * kInvOne);
    }
    if (view[2] <= focal * kCenter) {
        return {};
    }
    const f32 x = cx + (view[0] * focal / view[2]);
    const f32 y = cy + (view[1] * focal / view[2]);
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(view[2])) {
        return {};
    }
    return {x, y, view[2], 0, 0, view[0], view[1], focal, cx, cy};
}

PreciseVertex Project(const MATRIX& matrix, unsigned index, f32 focal, f32 cx, f32 cy) {
    const auto xy = PsxBackend_GteDataRead(index * 2U);
    const auto z = PsxBackend_GteDataRead((index * 2U) + 1U);
    return psx::ProjectSource(matrix, xy, static_cast<u16>(z), focal, cx, cy);
}

void CacheProjectedVertices(const SVECTOR* verts, i32* const* sxys, usize count) {
    if (!s_tracking || verts == nullptr || sxys == nullptr || count == 0U || count > kQuadVerts) {
        return;
    }
    MATRIX matrix{};
    ReadRotMatrix(&matrix);
    i32 cx = 0;
    i32 cy = 0;
    ReadGeomOffset(&cx, &cy);
    const auto focal = static_cast<f32>(ReadGeomScreen());
    const f32 fcx = static_cast<f32>(cx) - kCenter;
    const f32 fcy = static_cast<f32>(cy) - kCenter;
    std::array<PreciseVertex, kQuadVerts> projected{};
    for (usize i = 0U; i < count; ++i) {
        PreciseVertex v = ProjectVec(matrix, verts[i], focal, fcx, fcy);
        if (sxys[i] != nullptr) {
            std::memcpy(&v.packed, sxys[i], sizeof(v.packed));
            v.source = 0U;
            CacheVertex(sxys[i], v);
        }
        projected[i] = v;
    }
    if (count == 1U) {
        s_fifo[0] = s_fifo[1];
        s_fifo[1] = s_fifo[2];
        s_fifo[2] = projected[0];
    } else if (count == kFifoSize) {
        s_fifo[0] = projected[0];
        s_fifo[1] = projected[1];
        s_fifo[2] = projected[2];
    } else if (count == kQuadVerts) {
        s_fifo[0] = projected[1];
        s_fifo[1] = projected[2];
        s_fifo[2] = projected[kQuadLastIdx];
    }
}

template <usize N, typename Fn>
psx_long_t ProjectAndCache(const std::array<SVECTOR, N>& sv, std::array<i32*, N> sxys, Fn&& fn) {
    const psx_long_t ret = fn();
    if (s_tracking) {
        CacheProjectedVertices(sv.data(), sxys.data(), N);
    }
    return ret;
}

} // namespace

extern "C" void CaptureProjection(unsigned count) {
    if (!s_tracking || (count != 1U && count != kAxes)) {
        return;
    }
    MATRIX matrix{};
    ReadRotMatrix(&matrix);
    i32 cx = 0;
    i32 cy = 0;
    ReadGeomOffset(&cx, &cy);
    const auto focal = static_cast<f32>(ReadGeomScreen());
    for (unsigned i = 0U; i < count; ++i) {
        auto& point = s_screen[count == 1U ? 0U : i + 1U];
        point = Project(matrix, i, focal, static_cast<f32>(cx) - kCenter, static_cast<f32>(cy) - kCenter);
        if (count == 1U) {
            point.packed = PsxBackend_GteDataRead(kSxy + 2U);
            s_fifo[0] = s_fifo[1];
            s_fifo[1] = s_fifo[2];
            s_fifo[2] = point;
        } else {
            point.packed = PsxBackend_GteDataRead(kSxy + i);
            s_fifo[i] = point;
        }
    }
}

extern "C" void StoreProjection(const void* first) {
    if (!s_tracking || !s_hooks.store) {
        return;
    }
    s_hooks.store(first, s_screen.data());
}

extern "C" void StoreProjectionSingle(const void* dst, unsigned fifo_index) {
    if (!s_tracking || dst == nullptr || fifo_index >= kFifoSize) {
        return;
    }
    PreciseVertex v = s_fifo[fifo_index];
    if (v.depth <= 0.0F) {
        return;
    }
    std::memcpy(&v.packed, dst, sizeof(v.packed));
    v.source = 0U;
    CacheVertex(dst, v);
}

// NOLINTBEGIN(readability-identifier-naming)
extern "C" psx_long_t PsxPrecision_RotTransPers(SVECTOR* v0, i32* sxy, i32* p, i32* flag) {
    const SVECTOR sv = *v0;
    const psx_long_t ret = RotTransPers(v0, sxy, p, flag);
    if (s_tracking) {
        i32* const sxys[1]{sxy};
        CacheProjectedVertices(&sv, sxys, 1U);
    }
    return ret;
}

extern "C" psx_long_t PsxPrecision_RotTransPers3(SVECTOR* v0, SVECTOR* v1, SVECTOR* v2, i32* sxy0, i32* sxy1, i32* sxy2,
                                                 i32* p, i32* flag) {
    return ProjectAndCache<kTriVerts>({*v0, *v1, *v2}, {sxy0, sxy1, sxy2},
                                      [&] { return RotTransPers3(v0, v1, v2, sxy0, sxy1, sxy2, p, flag); });
}

extern "C" psx_long_t PsxPrecision_RotTransPers4(SVECTOR* v0, SVECTOR* v1, SVECTOR* v2, SVECTOR* v3, i32* sxy0,
                                                 i32* sxy1, i32* sxy2, i32* sxy3, i32* p, i32* flag) {
    return ProjectAndCache<kQuadVerts>({*v0, *v1, *v2, *v3}, {sxy0, sxy1, sxy2, sxy3},
                                       [&] { return RotTransPers4(v0, v1, v2, v3, sxy0, sxy1, sxy2, sxy3, p, flag); });
}

extern "C" psx_long_t PsxPrecision_RotAverage3(SVECTOR* v0, SVECTOR* v1, SVECTOR* v2, i32* sxy0, i32* sxy1, i32* sxy2,
                                               i32* p, i32* flag) {
    return ProjectAndCache<kTriVerts>({*v0, *v1, *v2}, {sxy0, sxy1, sxy2},
                                      [&] { return RotAverage3(v0, v1, v2, sxy0, sxy1, sxy2, p, flag); });
}

extern "C" psx_long_t PsxPrecision_RotAverage4(SVECTOR* v0, SVECTOR* v1, SVECTOR* v2, SVECTOR* v3, i32* sxy0, i32* sxy1,
                                               i32* sxy2, i32* sxy3, i32* p, i32* flag) {
    return ProjectAndCache<kQuadVerts>({*v0, *v1, *v2, *v3}, {sxy0, sxy1, sxy2, sxy3},
                                       [&] { return RotAverage4(v0, v1, v2, v3, sxy0, sxy1, sxy2, sxy3, p, flag); });
}
// NOLINTEND(readability-identifier-naming)

namespace psx {

PreciseVertex ProjectSource(const MATRIX& matrix, u32 xy, u16 z, f32 focal, f32 cx, f32 cy) noexcept {
    const SVECTOR sv{
        static_cast<i16>(xy),
        static_cast<i16>(xy >> 16U),
        static_cast<i16>(z),
        0,
    };
    PreciseVertex point = ProjectVec(matrix, sv, focal, cx, cy);
    if (point.depth <= 0.0F) {
        return {};
    }
    point.source = kFieldCoordinateTag | (static_cast<u64>(z) << kDepthShift) | xy;
    return point;
}

void InvalidateTransientProjections() noexcept {
    if (s_gen >= std::numeric_limits<u32>::max() - 1U) {
        s_gen = 2U;
        s_cache.fill({});
        return;
    }
    ++s_gen;
}

void InvalidateProjection() noexcept {
    s_screen = {};
    s_fifo = {};
    if (s_gen >= std::numeric_limits<u32>::max() - 2U) {
        s_cache.fill({});
        s_gen = 2U;
    } else {
        s_gen += 2U;
    }
    if (s_hooks.store) {
        s_hooks.store(nullptr, nullptr);
    }
}

void SetProjectionHooks(ProjectionHooks hooks) noexcept {
    s_hooks = hooks;
    InvalidateProjection();
}

void SetPrecision(bool enabled, bool track_motion) noexcept {
    const bool tracking = enabled || track_motion;
    if (s_tracking != tracking || s_enabled != enabled) {
        InvalidateProjection();
    }
    s_tracking = tracking;
    s_enabled = enabled;
}

bool PrecisionEnabled() noexcept {
    return s_enabled;
}

const PreciseVertex* FindProjection(const void* packet, FieldProjection* field) noexcept {
    if (field) {
        *field = {};
        if (s_tracking && s_hooks.field) {
            if (const auto* corners = s_hooks.field(packet, *field); corners || field->sprite_depth > 0.0F) {
                return corners;
            }
        }
    }
    return s_tracking && s_hooks.lookup ? s_hooks.lookup(packet) : nullptr;
}

bool FindProjectedVertices(const void* const* xy_addrs, usize count, PreciseVertex* out) noexcept {
    if (!s_tracking || xy_addrs == nullptr || out == nullptr || count == 0U) {
        return false;
    }
    for (usize i = 0U; i < count; ++i) {
        const PreciseVertex* v = LookupCachedVertex(xy_addrs[i]);
        if (v == nullptr) {
            return false;
        }
        out[i] = *v;
    }
    return true;
}

} // namespace psx
