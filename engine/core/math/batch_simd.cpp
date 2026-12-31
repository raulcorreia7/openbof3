#include <engine/core/hardware_caps.hpp>
#include <engine/core/math/batch_simd.hpp>
#include <engine/core/math/primitives_3d.hpp>

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
  #include <immintrin.h>
  #define ENGINE_MATH_SIMD_X86_ATTR 1
#else
  #define ENGINE_MATH_SIMD_X86_ATTR 0
#endif

#if defined(_MSC_VER) && (defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
  #include <immintrin.h>
  #define ENGINE_MATH_SIMD_MSVC_X86 1
#else
  #define ENGINE_MATH_SIMD_MSVC_X86 0
#endif

#if defined(__ARM_NEON) || defined(__ARM_NEON__) || defined(_M_ARM64)
  #include <arm_neon.h>
  #define ENGINE_MATH_SIMD_NEON 1
#else
  #define ENGINE_MATH_SIMD_NEON 0
#endif

#if defined(__wasm_simd128__)
  #include <wasm_simd128.h>
  #define ENGINE_MATH_SIMD_WASM 1
#else
  #define ENGINE_MATH_SIMD_WASM 0
#endif

namespace core::math {
namespace {

[[maybe_unused]] constexpr usize kSseLanes = 4u;
[[maybe_unused]] constexpr usize kAvxLanes = 8u;

using LerpFn = void (*)(const f32*, const f32*, f32*, usize, f32) noexcept;
using TransformFn = void (*)(const Mat4&, const Vec3*, Vec3*, usize) noexcept;
using CullFn = void (*)(const Frustum&, const f32*, const f32*, const f32*, const f32*, u8*, usize) noexcept;

struct MathSimdDispatch {
    LerpFn lerp;
    TransformFn transform;
    CullFn cull;
    cstr name;
};

void LerpF32Scalar(const f32* a, const f32* b, f32* out, usize count, f32 t) noexcept {
    for (usize i = 0u; i < count; ++i) out[i] = a[i] + (b[i] - a[i]) * t;
}

void TransformPointsMat4Scalar(const Mat4& m, const Vec3* in_pts, Vec3* out_pts, usize count) noexcept {
    for (usize i = 0u; i < count; ++i) out_pts[i] = TransformPoint(m, in_pts[i]);
}

void CullSpheresFrustumScalar(const Frustum& frustum, const f32* cx, const f32* cy, const f32* cz, const f32* radius,
                              u8* out_visible, usize count) noexcept {
    for (usize i = 0u; i < count; ++i) {
        const f32 r = radius[i];
        if (!(r >= 0.0f)) {
            out_visible[i] = 0u;
            continue;
        }
        bool vis = true;
        for (const Plane& p : frustum.planes) {
            if (p.normal.x * cx[i] + p.normal.y * cy[i] + p.normal.z * cz[i] + p.distance < -r) {
                vis = false;
                break;
            }
        }
        out_visible[i] = vis ? 1u : 0u;
    }
}

#if ENGINE_MATH_SIMD_X86_ATTR || ENGINE_MATH_SIMD_MSVC_X86

  #if ENGINE_MATH_SIMD_X86_ATTR
__attribute__((target("sse2")))
  #endif
void LerpF32Sse2(const f32* a, const f32* b, f32* out, usize count, f32 t) noexcept {
    const __m128 vt = _mm_set1_ps(t);
    usize i = 0u;
    for (; i + kSseLanes <= count; i += kSseLanes) {
        const __m128 va = _mm_loadu_ps(a + i);
        const __m128 vb = _mm_loadu_ps(b + i);
        _mm_storeu_ps(out + i, _mm_add_ps(va, _mm_mul_ps(_mm_sub_ps(vb, va), vt)));
    }
    LerpF32Scalar(a + i, b + i, out + i, count - i, t);
}

  #if ENGINE_MATH_SIMD_X86_ATTR
__attribute__((target("sse2"), always_inline)) inline
  #endif
    void StoreVec3UnalignedSse2(Vec3* dst, __m128 v) noexcept {
    // Direct unaligned XMM -> memory stores (zero tmp[4] stack STLF stall, safe for in-place transforms).
    _mm_store_sd(reinterpret_cast<double*>(&dst->x), _mm_castps_pd(v));
    _mm_store_ss(&dst->z, _mm_movehl_ps(v, v));
}

  #if ENGINE_MATH_SIMD_X86_ATTR
__attribute__((target("sse2")))
  #endif
void TransformPointsMat4Sse2(const Mat4& m, const Vec3* in_pts, Vec3* out_pts, usize count) noexcept {
    const __m128 c0 = _mm_loadu_ps(&m[0].x);
    const __m128 c1 = _mm_loadu_ps(&m[1].x);
    const __m128 c2 = _mm_loadu_ps(&m[2].x);
    const __m128 c3 = _mm_loadu_ps(&m[3].x);
    for (usize i = 0u; i < count; ++i) {
        const __m128 res =
            _mm_add_ps(_mm_add_ps(_mm_mul_ps(c0, _mm_set1_ps(in_pts[i].x)), _mm_mul_ps(c1, _mm_set1_ps(in_pts[i].y))),
                       _mm_add_ps(_mm_mul_ps(c2, _mm_set1_ps(in_pts[i].z)), c3));
        StoreVec3UnalignedSse2(out_pts + i, res);
    }
}

  #if ENGINE_MATH_SIMD_X86_ATTR
__attribute__((target("sse2")))
  #endif
void CullSpheresFrustumSse2(const Frustum& frustum, const f32* cx, const f32* cy, const f32* cz, const f32* radius,
                            u8* out_visible, usize count) noexcept {
    const __m128 zero = _mm_setzero_ps();
    usize i = 0u;
    for (; i + kSseLanes <= count; i += kSseLanes) {
        const __m128 x = _mm_loadu_ps(cx + i);
        const __m128 y = _mm_loadu_ps(cy + i);
        const __m128 z = _mm_loadu_ps(cz + i);
        const __m128 r = _mm_loadu_ps(radius + i);
        const __m128 neg_r = _mm_sub_ps(zero, r);
        __m128 mask = _mm_cmpge_ps(r, zero);
        for (const Plane& p : frustum.planes) {
            const __m128 d =
                _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(p.normal.x), x), _mm_mul_ps(_mm_set1_ps(p.normal.y), y)),
                           _mm_add_ps(_mm_mul_ps(_mm_set1_ps(p.normal.z), z), _mm_set1_ps(p.distance)));
            mask = _mm_and_ps(mask, _mm_cmpge_ps(d, neg_r));
        }
        const i32 bits = _mm_movemask_ps(mask);
        for (usize k = 0u; k < kSseLanes; ++k) out_visible[i + k] = static_cast<u8>((bits >> k) & 1);
    }
    CullSpheresFrustumScalar(frustum, cx + i, cy + i, cz + i, radius + i, out_visible + i, count - i);
}

  #if ENGINE_MATH_SIMD_X86_ATTR
__attribute__((target("avx2,fma")))
  #endif
void LerpF32Avx2Fma(const f32* a, const f32* b, f32* out, usize count, f32 t) noexcept {
    const __m256 vt = _mm256_set1_ps(t);
    usize i = 0u;
    for (; i + kAvxLanes <= count; i += kAvxLanes) {
        const __m256 va = _mm256_loadu_ps(a + i);
        const __m256 vb = _mm256_loadu_ps(b + i);
        _mm256_storeu_ps(out + i, _mm256_fmadd_ps(_mm256_sub_ps(vb, va), vt, va));
    }
    LerpF32Scalar(a + i, b + i, out + i, count - i, t);
}

  #if ENGINE_MATH_SIMD_X86_ATTR
__attribute__((target("avx2")))
  #endif
void LerpF32Avx2(const f32* a, const f32* b, f32* out, usize count, f32 t) noexcept {
    const __m256 vt = _mm256_set1_ps(t);
    usize i = 0u;
    for (; i + kAvxLanes <= count; i += kAvxLanes) {
        const __m256 va = _mm256_loadu_ps(a + i);
        const __m256 vb = _mm256_loadu_ps(b + i);
        _mm256_storeu_ps(out + i, _mm256_add_ps(va, _mm256_mul_ps(_mm256_sub_ps(vb, va), vt)));
    }
    LerpF32Scalar(a + i, b + i, out + i, count - i, t);
}

  #if ENGINE_MATH_SIMD_X86_ATTR
__attribute__((target("avx2")))
  #endif
void TransformPointsMat4Avx2(const Mat4& m, const Vec3* in_pts, Vec3* out_pts, usize count) noexcept {
    const __m128 c0_128 = _mm_loadu_ps(&m[0].x);
    const __m128 c1_128 = _mm_loadu_ps(&m[1].x);
    const __m128 c2_128 = _mm_loadu_ps(&m[2].x);
    const __m128 c3_128 = _mm_loadu_ps(&m[3].x);
    const __m256 c0 = _mm256_insertf128_ps(_mm256_castps128_ps256(c0_128), c0_128, 1);
    const __m256 c1 = _mm256_insertf128_ps(_mm256_castps128_ps256(c1_128), c1_128, 1);
    const __m256 c2 = _mm256_insertf128_ps(_mm256_castps128_ps256(c2_128), c2_128, 1);
    const __m256 c3 = _mm256_insertf128_ps(_mm256_castps128_ps256(c3_128), c3_128, 1);
    usize i = 0u;
    for (; i + 2u <= count; i += 2u) {
        const __m256 vx =
            _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_set1_ps(in_pts[i].x)), _mm_set1_ps(in_pts[i + 1u].x), 1);
        const __m256 vy =
            _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_set1_ps(in_pts[i].y)), _mm_set1_ps(in_pts[i + 1u].y), 1);
        const __m256 vz =
            _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_set1_ps(in_pts[i].z)), _mm_set1_ps(in_pts[i + 1u].z), 1);
        const __m256 res = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(c0, vx), _mm256_mul_ps(c1, vy)),
                                         _mm256_add_ps(_mm256_mul_ps(c2, vz), c3));
        const __m128 lo = _mm256_castps256_ps128(res);
        const __m128 hi = _mm256_extractf128_ps(res, 1);
        _mm_store_sd(reinterpret_cast<double*>(&out_pts[i].x), _mm_castps_pd(lo));
        _mm_store_ss(&out_pts[i].z, _mm_movehl_ps(lo, lo));
        _mm_store_sd(reinterpret_cast<double*>(&out_pts[i + 1u].x), _mm_castps_pd(hi));
        _mm_store_ss(&out_pts[i + 1u].z, _mm_movehl_ps(hi, hi));
    }
    if (i < count) {
        const __m128 res = _mm_add_ps(
            _mm_add_ps(_mm_mul_ps(c0_128, _mm_set1_ps(in_pts[i].x)), _mm_mul_ps(c1_128, _mm_set1_ps(in_pts[i].y))),
            _mm_add_ps(_mm_mul_ps(c2_128, _mm_set1_ps(in_pts[i].z)), c3_128));
        _mm_store_sd(reinterpret_cast<double*>(&out_pts[i].x), _mm_castps_pd(res));
        _mm_store_ss(&out_pts[i].z, _mm_movehl_ps(res, res));
    }
}

  #if ENGINE_MATH_SIMD_X86_ATTR
__attribute__((target("avx2,fma")))
  #endif
void TransformPointsMat4Avx2Fma(const Mat4& m, const Vec3* in_pts, Vec3* out_pts, usize count) noexcept {
    const __m128 c0_128 = _mm_loadu_ps(&m[0].x);
    const __m128 c1_128 = _mm_loadu_ps(&m[1].x);
    const __m128 c2_128 = _mm_loadu_ps(&m[2].x);
    const __m128 c3_128 = _mm_loadu_ps(&m[3].x);
    const __m256 c0 = _mm256_insertf128_ps(_mm256_castps128_ps256(c0_128), c0_128, 1);
    const __m256 c1 = _mm256_insertf128_ps(_mm256_castps128_ps256(c1_128), c1_128, 1);
    const __m256 c2 = _mm256_insertf128_ps(_mm256_castps128_ps256(c2_128), c2_128, 1);
    const __m256 c3 = _mm256_insertf128_ps(_mm256_castps128_ps256(c3_128), c3_128, 1);
    usize i = 0u;
    for (; i + 2u <= count; i += 2u) {
        const __m256 vx =
            _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_set1_ps(in_pts[i].x)), _mm_set1_ps(in_pts[i + 1u].x), 1);
        const __m256 vy =
            _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_set1_ps(in_pts[i].y)), _mm_set1_ps(in_pts[i + 1u].y), 1);
        const __m256 vz =
            _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_set1_ps(in_pts[i].z)), _mm_set1_ps(in_pts[i + 1u].z), 1);
        const __m256 res = _mm256_fmadd_ps(c0, vx, _mm256_fmadd_ps(c1, vy, _mm256_fmadd_ps(c2, vz, c3)));
        const __m128 lo = _mm256_castps256_ps128(res);
        const __m128 hi = _mm256_extractf128_ps(res, 1);
        _mm_store_sd(reinterpret_cast<double*>(&out_pts[i].x), _mm_castps_pd(lo));
        _mm_store_ss(&out_pts[i].z, _mm_movehl_ps(lo, lo));
        _mm_store_sd(reinterpret_cast<double*>(&out_pts[i + 1u].x), _mm_castps_pd(hi));
        _mm_store_ss(&out_pts[i + 1u].z, _mm_movehl_ps(hi, hi));
    }
    if (i < count) {
        const __m128 res = _mm_fmadd_ps(
            c0_128, _mm_set1_ps(in_pts[i].x),
            _mm_fmadd_ps(c1_128, _mm_set1_ps(in_pts[i].y), _mm_fmadd_ps(c2_128, _mm_set1_ps(in_pts[i].z), c3_128)));
        _mm_store_sd(reinterpret_cast<double*>(&out_pts[i].x), _mm_castps_pd(res));
        _mm_store_ss(&out_pts[i].z, _mm_movehl_ps(res, res));
    }
}

  #if ENGINE_MATH_SIMD_X86_ATTR
__attribute__((target("avx2,fma")))
  #endif
void CullSpheresFrustumAvx2Fma(const Frustum& frustum, const f32* cx, const f32* cy, const f32* cz, const f32* radius,
                               u8* out_visible, usize count) noexcept {
    const __m256 zero = _mm256_setzero_ps();
    usize i = 0u;
    for (; i + kAvxLanes <= count; i += kAvxLanes) {
        const __m256 x = _mm256_loadu_ps(cx + i);
        const __m256 y = _mm256_loadu_ps(cy + i);
        const __m256 z = _mm256_loadu_ps(cz + i);
        const __m256 r = _mm256_loadu_ps(radius + i);
        const __m256 neg_r = _mm256_sub_ps(zero, r);
        __m256 mask = _mm256_cmp_ps(r, zero, _CMP_GE_OQ);
        for (const Plane& p : frustum.planes) {
            __m256 d = _mm256_fmadd_ps(_mm256_set1_ps(p.normal.x), x, _mm256_set1_ps(p.distance));
            d = _mm256_fmadd_ps(_mm256_set1_ps(p.normal.y), y, d);
            d = _mm256_fmadd_ps(_mm256_set1_ps(p.normal.z), z, d);
            mask = _mm256_and_ps(mask, _mm256_cmp_ps(d, neg_r, _CMP_GE_OQ));
        }
        const i32 bits = _mm256_movemask_ps(mask);
        for (usize k = 0u; k < kAvxLanes; ++k) out_visible[i + k] = static_cast<u8>((bits >> k) & 1);
    }
    CullSpheresFrustumScalar(frustum, cx + i, cy + i, cz + i, radius + i, out_visible + i, count - i);
}

#endif // ENGINE_MATH_SIMD_X86_ATTR || ENGINE_MATH_SIMD_MSVC_X86

#if ENGINE_MATH_SIMD_NEON
void LerpF32Neon(const f32* a, const f32* b, f32* out, usize count, f32 t) noexcept {
    const float32x4_t vt = vdupq_n_f32(t);
    usize i = 0u;
    for (; i + kSseLanes <= count; i += kSseLanes) {
        const float32x4_t va = vld1q_f32(a + i);
        const float32x4_t vb = vld1q_f32(b + i);
        vst1q_f32(out + i, vmlaq_f32(va, vsubq_f32(vb, va), vt));
    }
    LerpF32Scalar(a + i, b + i, out + i, count - i, t);
}
#endif

#if ENGINE_MATH_SIMD_WASM
void LerpF32Wasm(const f32* a, const f32* b, f32* out, usize count, f32 t) noexcept {
    const v128_t vt = wasm_f32x4_splat(t);
    usize i = 0u;
    for (; i + kSseLanes <= count; i += kSseLanes) {
        const v128_t va = wasm_v128_load(a + i);
        const v128_t vb = wasm_v128_load(b + i);
        wasm_v128_store(out + i, wasm_f32x4_add(va, wasm_f32x4_mul(wasm_f32x4_sub(vb, va), vt)));
    }
    LerpF32Scalar(a + i, b + i, out + i, count - i, t);
}
#endif

MathSimdDispatch SelectMathSimd() noexcept {
    MathSimdDispatch d{&LerpF32Scalar, &TransformPointsMat4Scalar, &CullSpheresFrustumScalar, "Portable"};
#if ENGINE_MATH_SIMD_X86_ATTR || ENGINE_MATH_SIMD_MSVC_X86
    const CpuCapabilities& caps = CpuFeatures();
    if (caps.has_avx2 && caps.has_fma) {
        return {&LerpF32Avx2Fma, &TransformPointsMat4Avx2Fma, &CullSpheresFrustumAvx2Fma, "CPU/AVX2+FMA"};
    }
    if (caps.has_avx2) {
        return {&LerpF32Avx2, &TransformPointsMat4Avx2, &CullSpheresFrustumSse2, "CPU/AVX2"};
    }
    if (caps.has_sse2) {
        return {&LerpF32Sse2, &TransformPointsMat4Sse2, &CullSpheresFrustumSse2, "CPU/SSE2"};
    }
#elif ENGINE_MATH_SIMD_NEON
    d.lerp = &LerpF32Neon;
    d.name = "CPU/NEON";
#elif ENGINE_MATH_SIMD_WASM
    d.lerp = &LerpF32Wasm;
    d.name = "WASM/SIMD128";
#endif
    return d;
}

const MathSimdDispatch& ActiveMathSimd() noexcept {
    static const MathSimdDispatch k_dispatch = SelectMathSimd();
    return k_dispatch;
}

} // namespace

void LerpF32Batch(const f32* a, const f32* b, f32* out, usize count, f32 t) noexcept {
    if (a == nullptr || b == nullptr || out == nullptr || count == 0u) return;
    ActiveMathSimd().lerp(a, b, out, count, t);
}

void TransformPointsMat4Batch(const Mat4& m, const Vec3* in_pts, Vec3* out_pts, usize count) noexcept {
    if (in_pts == nullptr || out_pts == nullptr || count == 0u) return;
    ActiveMathSimd().transform(m, in_pts, out_pts, count);
}

void CullSpheresFrustumBatch(const Frustum& frustum, const f32* cx, const f32* cy, const f32* cz, const f32* radius,
                             u8* out_visible, usize count) noexcept {
    if (cx == nullptr || cy == nullptr || cz == nullptr || radius == nullptr || out_visible == nullptr || count == 0u) {
        return;
    }
    ActiveMathSimd().cull(frustum, cx, cy, cz, radius, out_visible, count);
}

cstr MathSimdTargetName() noexcept {
    return ActiveMathSimd().name;
}

} // namespace core::math
