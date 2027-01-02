#include <engine/core/hardware_caps.hpp>
#include <engine/vfx/particles.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
  #include <immintrin.h>
  #define VFX_SIMD_X86_ATTR 1
#else
  #define VFX_SIMD_X86_ATTR 0
#endif

#if defined(__ARM_NEON) || defined(__ARM_NEON__) || defined(_M_ARM64)
  #include <arm_neon.h>
  #define VFX_SIMD_NEON 1
#else
  #define VFX_SIMD_NEON 0
#endif

#if defined(__wasm_simd128__)
  #include <wasm_simd128.h>
  #define VFX_SIMD_WASM 1
#else
  #define VFX_SIMD_WASM 0
#endif

namespace vfx {
namespace {

inline constexpr i32 kStepMulQ16 = 1092; // (1/60) * 65536
inline constexpr u32 kTraitCollidesBit = static_cast<u32>(ParticleTrait::Collides);
inline constexpr u32 kTraitFluidBit = static_cast<u32>(ParticleTrait::AffectedByFluid);
inline constexpr u32 kTraitCurlBit = static_cast<u32>(ParticleTrait::AffectedByCurl);
inline constexpr u32 kDeadStateShift = 4u;
inline constexpr u32 kStateMask = 0x07u;
inline constexpr u32 kDeadStateVal = static_cast<u32>(ParticleState::Dead);
inline constexpr u32 kWaterStateVal = static_cast<u32>(ParticleState::Waterborne);
inline constexpr u32 kRestStateVal = static_cast<u32>(ParticleState::Resting);
inline constexpr u32 kEmbedStateVal = static_cast<u32>(ParticleState::Embedded);

[[nodiscard]] constexpr i32 SatQ16(i64 v) noexcept {
    constexpr i64 kMin = -2147483647LL;
    constexpr i64 kMax = 2147483647LL;
    return static_cast<i32>(v < kMin ? kMin : (v > kMax ? kMax : v));
}

void StepBlockScalar(ParticleBlock8& blk, const StepEnv& env) noexcept {
    const i32 grav_step = static_cast<i32>(env.gravity_y_q8) >> 6;
    const i32 drag = static_cast<i32>(env.drag_q12);
    const i32 curl_amp = static_cast<i32>(env.curl_amp_q8);
    const i32 wx = static_cast<i32>(env.wind_x_q8);
    const i32 wy = static_cast<i32>(env.wind_y_q8);
    const i32 wz = static_cast<i32>(env.wind_z_q8);

    for (usize lane = 0u; lane < kBlockLanes; ++lane) {
        const u32 fl = blk.flags[lane];
        const u32 state = (fl >> kDeadStateShift) & kStateMask;
        if (state == kDeadStateVal || state == kRestStateVal || state == kEmbedStateVal) continue;

        const u16 next_age = static_cast<u16>(blk.age[lane] + 1u);
        blk.age[lane] = next_age;
        if (next_age >= blk.life[lane]) {
            blk.flags[lane] = SetPackedState(fl, ParticleState::Dead);
            continue;
        }

        const u32 traits = (fl >> 7u) & 0x1FFu;
        i32 vx = blk.vel_x[lane];
        i32 vy = blk.vel_y[lane];
        i32 vz = blk.vel_z[lane];

        if (state != kWaterStateVal) vy += grav_step;
        if ((traits & kTraitFluidBit) != 0u) {
            vx += ((wx - vx) * drag) >> 12;
            vy += ((wy - vy) * drag) >> 12;
            vz += ((wz - vz) * drag) >> 12;
        }
        if ((traits & kTraitCurlBit) != 0u && curl_amp != 0) {
            const i32 gx = blk.pos_x[lane] >> 16;
            const i32 gy = blk.pos_y[lane] >> 16;
            const i32 gz = blk.pos_z[lane] >> 16;
            const u32 s = static_cast<u32>(blk.seed[lane]) ^ (env.tick >> 2u);
            const i32 nx = HashNoiseQ12(gx, gy + 1, gz, s);
            const i32 nz = HashNoiseQ12(gx + 1, gy, gz, s ^ 0xA5A5u);
            vx += (nx * curl_amp) >> 14;
            vz += (nz * curl_amp) >> 14;
        }

        vx = std::clamp(vx, -32767, 32767);
        vy = std::clamp(vy, -32767, 32767);
        vz = std::clamp(vz, -32767, 32767);
        blk.vel_x[lane] = static_cast<i16>(vx);
        blk.vel_y[lane] = static_cast<i16>(vy);
        blk.vel_z[lane] = static_cast<i16>(vz);

        const i32 dx = (vx * kStepMulQ16) >> 8;
        const i32 dy = (vy * kStepMulQ16) >> 8;
        const i32 dz = (vz * kStepMulQ16) >> 8;

        blk.pos_x[lane] = SatQ16(static_cast<i64>(blk.pos_x[lane]) + dx);
        blk.pos_y[lane] = SatQ16(static_cast<i64>(blk.pos_y[lane]) + dy);
        blk.pos_z[lane] = SatQ16(static_cast<i64>(blk.pos_z[lane]) + dz);
        blk.prev_dx[lane] = ClampQ16ToI16(dx >> 4);
        blk.prev_dy[lane] = ClampQ16ToI16(dy >> 4);
        blk.prev_dz[lane] = ClampQ16ToI16(dz >> 4);
        blk.rot[lane] = static_cast<u16>(blk.rot[lane] + static_cast<u16>((blk.spin[lane] * 2) >> 1));
    }
    (void)kTraitCollidesBit;
}

#if VFX_SIMD_X86_ATTR

__attribute__((target("sse2"), always_inline)) inline __m128i MulLoI32Sse2(__m128i a, __m128i b) noexcept {
    const __m128i p02 = _mm_mul_epu32(a, b);
    const __m128i p13 = _mm_mul_epu32(_mm_srli_si128(a, 4), _mm_srli_si128(b, 4));
    return _mm_unpacklo_epi32(_mm_shuffle_epi32(p02, _MM_SHUFFLE(0, 0, 2, 0)),
                              _mm_shuffle_epi32(p13, _MM_SHUFFLE(0, 0, 2, 0)));
}

__attribute__((target("sse2"), always_inline)) inline __m128i ClampI16InI32Sse2(__m128i v, __m128i lo,
                                                                                __m128i hi) noexcept {
    const __m128i gt = _mm_cmpgt_epi32(v, hi);
    v = _mm_or_si128(_mm_and_si128(gt, hi), _mm_andnot_si128(gt, v));
    const __m128i lt = _mm_cmplt_epi32(v, lo);
    return _mm_or_si128(_mm_and_si128(lt, lo), _mm_andnot_si128(lt, v));
}

__attribute__((target("sse2"), always_inline)) inline __m128i UnpackI16x4Sse2(const i16* src) noexcept {
    const __m128i s = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(src));
    return _mm_srai_epi32(_mm_unpacklo_epi16(s, s), 16);
}

__attribute__((target("avx2"), always_inline)) inline __m128i PackI16x8Avx2(const __m256i& v) noexcept {
    return _mm_packs_epi32(_mm256_castsi256_si128(v), _mm256_extracti128_si256(v, 1));
}

__attribute__((target("sse2"))) void StepBlockSse2Half(ParticleBlock8& blk, usize offset, const StepEnv& env) noexcept {
    const __m128i grav_v = _mm_set1_epi32(static_cast<i32>(env.gravity_y_q8) >> 6);
    const __m128i drag_v = _mm_set1_epi32(static_cast<i32>(env.drag_q12));
    const __m128i wx_v = _mm_set1_epi32(static_cast<i32>(env.wind_x_q8));
    const __m128i wy_v = _mm_set1_epi32(static_cast<i32>(env.wind_y_q8));
    const __m128i wz_v = _mm_set1_epi32(static_cast<i32>(env.wind_z_q8));
    const __m128i step_v = _mm_set1_epi32(kStepMulQ16);
    const __m128i clamp_lo = _mm_set1_epi32(-32767);
    const __m128i clamp_hi = _mm_set1_epi32(32767);

    __m128i vx = UnpackI16x4Sse2(blk.vel_x + offset);
    __m128i vy = _mm_add_epi32(UnpackI16x4Sse2(blk.vel_y + offset), grav_v);
    __m128i vz = UnpackI16x4Sse2(blk.vel_z + offset);

    vx = _mm_add_epi32(vx, _mm_srai_epi32(MulLoI32Sse2(_mm_sub_epi32(wx_v, vx), drag_v), 12));
    vy = _mm_add_epi32(vy, _mm_srai_epi32(MulLoI32Sse2(_mm_sub_epi32(wy_v, vy), drag_v), 12));
    vz = _mm_add_epi32(vz, _mm_srai_epi32(MulLoI32Sse2(_mm_sub_epi32(wz_v, vz), drag_v), 12));

    vx = ClampI16InI32Sse2(vx, clamp_lo, clamp_hi);
    vy = ClampI16InI32Sse2(vy, clamp_lo, clamp_hi);
    vz = ClampI16InI32Sse2(vz, clamp_lo, clamp_hi);

    const __m128i dx = _mm_srai_epi32(MulLoI32Sse2(vx, step_v), 8);
    const __m128i dy = _mm_srai_epi32(MulLoI32Sse2(vy, step_v), 8);
    const __m128i dz = _mm_srai_epi32(MulLoI32Sse2(vz, step_v), 8);

    const __m128i px = _mm_loadu_si128(reinterpret_cast<const __m128i*>(blk.pos_x + offset));
    const __m128i py = _mm_loadu_si128(reinterpret_cast<const __m128i*>(blk.pos_y + offset));
    const __m128i pz = _mm_loadu_si128(reinterpret_cast<const __m128i*>(blk.pos_z + offset));

    _mm_storeu_si128(reinterpret_cast<__m128i*>(blk.pos_x + offset), _mm_add_epi32(px, dx));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(blk.pos_y + offset), _mm_add_epi32(py, dy));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(blk.pos_z + offset), _mm_add_epi32(pz, dz));

    _mm_storel_epi64(reinterpret_cast<__m128i*>(blk.vel_x + offset), _mm_packs_epi32(vx, vx));
    _mm_storel_epi64(reinterpret_cast<__m128i*>(blk.vel_y + offset), _mm_packs_epi32(vy, vy));
    _mm_storel_epi64(reinterpret_cast<__m128i*>(blk.vel_z + offset), _mm_packs_epi32(vz, vz));

    _mm_storel_epi64(reinterpret_cast<__m128i*>(blk.prev_dx + offset), _mm_packs_epi32(_mm_srai_epi32(dx, 4), dx));
    _mm_storel_epi64(reinterpret_cast<__m128i*>(blk.prev_dy + offset), _mm_packs_epi32(_mm_srai_epi32(dy, 4), dy));
    _mm_storel_epi64(reinterpret_cast<__m128i*>(blk.prev_dz + offset), _mm_packs_epi32(_mm_srai_epi32(dz, 4), dz));

    for (usize i = 0u; i < 4u; ++i) {
        blk.age[offset + i] = static_cast<u16>(blk.age[offset + i] + 1u);
        blk.rot[offset + i] = static_cast<u16>(blk.rot[offset + i] + static_cast<u16>((blk.spin[offset + i] * 2) >> 1));
    }
}

__attribute__((target("sse2"))) void StepBlockSse2(ParticleBlock8& blk, const StepEnv& env) noexcept {
    // Only take SIMD when both halves are safe to avoid double-stepping on fallback.
    for (usize i = 0u; i < kBlockLanes; ++i) {
        const u32 fl = blk.flags[i];
        const u32 st = (fl >> kDeadStateShift) & kStateMask;
        const u32 tr = (fl >> 7u) & 0x1FFu;
        if ((st != static_cast<u32>(ParticleState::Airborne) && st != static_cast<u32>(ParticleState::Sliding)) ||
            (tr & kTraitFluidBit) == 0u || ((tr & kTraitCurlBit) != 0u && env.curl_amp_q8 != 0) ||
            static_cast<u32>(blk.age[i]) + 1u >= blk.life[i]) {
            StepBlockScalar(blk, env);
            return;
        }
        const i64 px = blk.pos_x[i];
        const i64 py = blk.pos_y[i];
        const i64 pz = blk.pos_z[i];
        if (px > 2000000000LL || px < -2000000000LL || py > 2000000000LL || py < -2000000000LL || pz > 2000000000LL ||
            pz < -2000000000LL) {
            StepBlockScalar(blk, env);
            return;
        }
    }
    StepBlockSse2Half(blk, 0u, env);
    StepBlockSse2Half(blk, 4u, env);
}

__attribute__((target("avx2"))) void StepBlockAvx2(ParticleBlock8& blk, const StepEnv& env) noexcept {
    // Contiguous 8-wide integer loads only: zero gather instructions.
    for (usize i = 0u; i < kBlockLanes; ++i) {
        const u32 fl = blk.flags[i];
        const u32 st = (fl >> kDeadStateShift) & kStateMask;
        const u32 tr = (fl >> 7u) & 0x1FFu;
        if ((st != static_cast<u32>(ParticleState::Airborne) && st != static_cast<u32>(ParticleState::Sliding)) ||
            (tr & kTraitFluidBit) == 0u || ((tr & kTraitCurlBit) != 0u && env.curl_amp_q8 != 0) ||
            static_cast<u32>(blk.age[i]) + 1u >= blk.life[i]) {
            StepBlockScalar(blk, env);
            return;
        }
        const i64 px = blk.pos_x[i];
        const i64 py = blk.pos_y[i];
        const i64 pz = blk.pos_z[i];
        if (px > 2000000000LL || px < -2000000000LL || py > 2000000000LL || py < -2000000000LL || pz > 2000000000LL ||
            pz < -2000000000LL) {
            StepBlockScalar(blk, env);
            return;
        }
    }

    const __m256i grav_v = _mm256_set1_epi32(static_cast<i32>(env.gravity_y_q8) >> 6);
    const __m256i drag_v = _mm256_set1_epi32(static_cast<i32>(env.drag_q12));
    const __m256i wx_v = _mm256_set1_epi32(static_cast<i32>(env.wind_x_q8));
    const __m256i wy_v = _mm256_set1_epi32(static_cast<i32>(env.wind_y_q8));
    const __m256i wz_v = _mm256_set1_epi32(static_cast<i32>(env.wind_z_q8));
    const __m256i step_v = _mm256_set1_epi32(kStepMulQ16);
    const __m256i clamp_lo = _mm256_set1_epi32(-32767);
    const __m256i clamp_hi = _mm256_set1_epi32(32767);

    __m256i vx = _mm256_cvtepi16_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(blk.vel_x)));
    __m256i vy =
        _mm256_add_epi32(_mm256_cvtepi16_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(blk.vel_y))), grav_v);
    __m256i vz = _mm256_cvtepi16_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(blk.vel_z)));

    vx = _mm256_add_epi32(vx, _mm256_srai_epi32(_mm256_mullo_epi32(_mm256_sub_epi32(wx_v, vx), drag_v), 12));
    vy = _mm256_add_epi32(vy, _mm256_srai_epi32(_mm256_mullo_epi32(_mm256_sub_epi32(wy_v, vy), drag_v), 12));
    vz = _mm256_add_epi32(vz, _mm256_srai_epi32(_mm256_mullo_epi32(_mm256_sub_epi32(wz_v, vz), drag_v), 12));

    vx = _mm256_min_epi32(_mm256_max_epi32(vx, clamp_lo), clamp_hi);
    vy = _mm256_min_epi32(_mm256_max_epi32(vy, clamp_lo), clamp_hi);
    vz = _mm256_min_epi32(_mm256_max_epi32(vz, clamp_lo), clamp_hi);

    const __m256i dx = _mm256_srai_epi32(_mm256_mullo_epi32(vx, step_v), 8);
    const __m256i dy = _mm256_srai_epi32(_mm256_mullo_epi32(vy, step_v), 8);
    const __m256i dz = _mm256_srai_epi32(_mm256_mullo_epi32(vz, step_v), 8);

    const __m256i px = _mm256_load_si256(reinterpret_cast<const __m256i*>(blk.pos_x));
    const __m256i py = _mm256_load_si256(reinterpret_cast<const __m256i*>(blk.pos_y));
    const __m256i pz = _mm256_load_si256(reinterpret_cast<const __m256i*>(blk.pos_z));

    _mm256_store_si256(reinterpret_cast<__m256i*>(blk.pos_x), _mm256_add_epi32(px, dx));
    _mm256_store_si256(reinterpret_cast<__m256i*>(blk.pos_y), _mm256_add_epi32(py, dy));
    _mm256_store_si256(reinterpret_cast<__m256i*>(blk.pos_z), _mm256_add_epi32(pz, dz));

    _mm_storeu_si128(reinterpret_cast<__m128i*>(blk.vel_x), PackI16x8Avx2(vx));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(blk.vel_y), PackI16x8Avx2(vy));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(blk.vel_z), PackI16x8Avx2(vz));

    _mm_storeu_si128(reinterpret_cast<__m128i*>(blk.prev_dx), PackI16x8Avx2(_mm256_srai_epi32(dx, 4)));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(blk.prev_dy), PackI16x8Avx2(_mm256_srai_epi32(dy, 4)));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(blk.prev_dz), PackI16x8Avx2(_mm256_srai_epi32(dz, 4)));

    const __m128i age = _mm_loadu_si128(reinterpret_cast<const __m128i*>(blk.age));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(blk.age), _mm_add_epi16(age, _mm_set1_epi16(1)));

    const __m128i rot = _mm_loadu_si128(reinterpret_cast<const __m128i*>(blk.rot));
    const __m128i spin = _mm_loadu_si128(reinterpret_cast<const __m128i*>(blk.spin));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(blk.rot), _mm_add_epi16(rot, spin));
}

#endif // VFX_SIMD_X86_ATTR

[[nodiscard]] f32 ClampHermiteAxis(f32 p0, f32 p1, f32 v0, f32 v1, f32 dt, f32 val) noexcept {
    const f32 pad = std::max(std::abs(v0), std::abs(v1)) * dt;
    const f32 lo = std::min(p0, p1) - pad;
    const f32 hi = std::max(p0, p1) + pad;
    return std::clamp(val, lo, hi);
}

[[nodiscard]] f32 Luminance(FVec3 c) noexcept {
    return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z;
}

} // namespace

bool IsIsaSupported(SimIsa isa) noexcept {
    switch (isa) {
    case SimIsa::Auto:
    case SimIsa::Scalar:
        return true;
    case SimIsa::Sse2:
    case SimIsa::Avx2:
#if VFX_SIMD_X86_ATTR
        return true;
#else
        return false;
#endif
    case SimIsa::Neon:
#if VFX_SIMD_NEON
        return true;
#else
        return false;
#endif
    case SimIsa::Wasm128:
#if VFX_SIMD_WASM
        return true;
#else
        return false;
#endif
    }
    return false;
}

SimIsa ResolveActiveSimIsa() noexcept {
    const auto& cpu = core::CpuFeatures();
#if VFX_SIMD_X86_ATTR
    if (cpu.has_avx2) return SimIsa::Avx2;
    if (cpu.has_sse2) return SimIsa::Sse2;
#elif VFX_SIMD_NEON
    (void)cpu;
    return SimIsa::Neon;
#elif VFX_SIMD_WASM
    (void)cpu;
    return SimIsa::Wasm128;
#else
    (void)cpu;
#endif
    return SimIsa::Scalar;
}

const char* SimIsaName(SimIsa isa) noexcept {
    static constexpr std::array<const char*, 6u> kNames{"auto", "scalar", "sse2", "avx2", "neon", "wasm128"};
    const usize idx = static_cast<usize>(isa);
    return idx < kNames.size() ? kNames[idx] : "unknown";
}

f32 BeerLambertFade(f32 linear_depth_m, f32 soft_width_m) noexcept {
    if (linear_depth_m <= 0.0f) return 0.0f;
    const f32 w = std::max(soft_width_m, 1.0e-4f);
    const f32 sigma_t = 4.60517f / w;
    return std::clamp(1.0f - std::exp(-sigma_t * linear_depth_m), 0.0f, 1.0f);
}

PremulSample PackPremultiplied(FVec3 emission, FVec3 body_rgb, f32 alpha) noexcept {
    const f32 a = std::clamp(alpha, 0.0f, 1.0f);
    return PremulSample{
        .r = std::max(0.0f, emission.x) + a * std::max(0.0f, body_rgb.x),
        .g = std::max(0.0f, emission.y) + a * std::max(0.0f, body_rgb.y),
        .b = std::max(0.0f, emission.z) + a * std::max(0.0f, body_rgb.z),
        .a = a,
    };
}

f32 DualLobeHenyeyGreenstein(f32 cos_theta, f32 g0, f32 g1, f32 weight) noexcept {
    const f32 cg0 = std::clamp(g0, -0.90f, 0.90f);
    const f32 cg1 = std::clamp(g1, -0.90f, 0.90f);
    const f32 w = std::clamp(weight, 0.0f, 1.0f);
    const f32 c = std::clamp(cos_theta, -1.0f, 1.0f);
    const auto hg = [c](f32 g) noexcept -> f32 {
        const f32 g2 = g * g;
        const f32 denom = std::max(1.0e-4f, 1.0f + g2 - 2.0f * g * c);
        return (1.0f - g2) / (4.0f * std::numbers::pi_v<f32> * denom * std::sqrt(denom));
    };
    return w * hg(cg0) + (1.0f - w) * hg(cg1);
}

f32 BloomExcessSoftKnee(f32 luminance, f32 threshold, f32 soft_knee) noexcept {
    if (luminance <= 0.0f) return 0.0f;
    const f32 knee = std::max(threshold * soft_knee, 1.0e-4f);
    const f32 soft = std::clamp(luminance - threshold + knee, 0.0f, 2.0f * knee);
    const f32 contrib = (soft * soft) / (4.0f * knee);
    return std::max(contrib, luminance - threshold);
}

Oklch LinearRgbToOklch(FVec3 rgb) noexcept {
    const f32 r = std::max(0.0f, rgb.x);
    const f32 g = std::max(0.0f, rgb.y);
    const f32 b = std::max(0.0f, rgb.z);
    const f32 l = 0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b;
    const f32 m = 0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b;
    const f32 s = 0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b;
    const f32 lc = std::cbrt(l);
    const f32 mc = std::cbrt(m);
    const f32 sc = std::cbrt(s);
    const f32 ol = 0.2104542553f * lc + 0.7936177850f * mc - 0.0040720468f * sc;
    const f32 oa = 1.9779984951f * lc - 2.4285922050f * mc + 0.4505937099f * sc;
    const f32 ob = 0.0259040371f * lc + 0.7827717662f * mc - 0.8086757660f * sc;
    const f32 c = std::sqrt(oa * oa + ob * ob);
    f32 h = std::atan2(ob, oa) * (180.0f / std::numbers::pi_v<f32>);
    if (h < 0.0f) h += 360.0f;
    return Oklch{ol, c, h};
}

FVec3 OklchToLinearRgb(Oklch lch) noexcept {
    const f32 rad = lch.h_deg * (std::numbers::pi_v<f32> / 180.0f);
    const f32 oa = lch.c * std::cos(rad);
    const f32 ob = lch.c * std::sin(rad);
    const f32 lc = lch.l + 0.3963377774f * oa + 0.2158037573f * ob;
    const f32 mc = lch.l - 0.1055613458f * oa - 0.0638541728f * ob;
    const f32 sc = lch.l - 0.0894841775f * oa - 1.2914855480f * ob;
    const f32 l = lc * lc * lc;
    const f32 m = mc * mc * mc;
    const f32 s = sc * sc * sc;
    return FVec3{
        std::max(0.0f, 4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s),
        std::max(0.0f, -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s),
        std::max(0.0f, -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s),
    };
}

FVec3 ToneMapOklchPreserveHue(FVec3 hdr_rgb) noexcept {
    const Oklch in = LinearRgbToOklch(hdr_rgb);
    if (in.l <= 0.0f) return FVec3{};
    // L-only exponential shoulder keeping exact hue angle inside linear sRGB gamut via ray clamp.
    const f32 l_mapped = std::clamp(in.l / (1.0f + in.l * 0.45f), 0.0f, 0.95f);
    const f32 rad = in.h_deg * (std::numbers::pi_v<f32> / 180.0f);
    const f32 cos_h = std::cos(rad);
    const f32 sin_h = std::sin(rad);
    const auto to_unclamped = [&](f32 c) noexcept -> FVec3 {
        const f32 oa = c * cos_h;
        const f32 ob = c * sin_h;
        const f32 lc = l_mapped + 0.3963377774f * oa + 0.2158037573f * ob;
        const f32 mc = l_mapped - 0.1055613458f * oa - 0.0638541728f * ob;
        const f32 sc = l_mapped - 0.0894841775f * oa - 1.2914855480f * ob;
        const f32 l = lc * lc * lc;
        const f32 m = mc * mc * mc;
        const f32 s = sc * sc * sc;
        return FVec3{
            4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s,
            -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s,
            -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s,
        };
    };

    f32 lo = 0.0f;
    f32 hi = in.c * (l_mapped / in.l);
    const FVec3 probe = to_unclamped(hi);
    if (probe.x < 0.0f || probe.y < 0.0f || probe.z < 0.0f) {
        for (int it = 0; it < 10; ++it) {
            const f32 mid = 0.5f * (lo + hi);
            const FVec3 mrgb = to_unclamped(mid);
            if (mrgb.x >= 0.0f && mrgb.y >= 0.0f && mrgb.z >= 0.0f) {
                lo = mid;
            } else {
                hi = mid;
            }
        }
        hi = lo;
    }

    FVec3 rgb = to_unclamped(hi);
    rgb.x = std::max(0.0f, rgb.x);
    rgb.y = std::max(0.0f, rgb.y);
    rgb.z = std::max(0.0f, rgb.z);
    // Uniform scale-down preserves exact chromaticity / hue angle.
    const f32 peak = std::max({rgb.x, rgb.y, rgb.z});
    if (peak > kMaxChannelU8) {
        const f32 scale = kMaxChannelU8 / peak;
        rgb.x *= scale;
        rgb.y *= scale;
        rgb.z *= scale;
    }
    return rgb;
}

f32 HueDeltaDeg(f32 a_deg, f32 b_deg) noexcept {
    f32 d = std::fmod(a_deg - b_deg, 360.0f);
    if (d > 180.0f) d -= 360.0f;
    if (d < -180.0f) d += 360.0f;
    return std::abs(d);
}

f32 RedShare(FVec3 rgb) noexcept {
    const f32 r = std::max(0.0f, rgb.x);
    const f32 g = std::max(0.0f, rgb.y);
    const f32 b = std::max(0.0f, rgb.z);
    const f32 sum = r + g + b;
    return sum > 1.0e-5f ? (r / sum) : 0.0f;
}

bool CheckContrastRatio(FVec3 a, FVec3 b, f32 min_ratio) noexcept {
    const f32 la = Luminance(a);
    const f32 lb = Luminance(b);
    const f32 hi = std::max(la, lb);
    const f32 lo = std::min(la, lb);
    return ((hi + 0.05f) / (lo + 0.05f)) >= min_ratio;
}

FlashGovernor::Decision FlashGovernor::Evaluate(const Request& req) noexcept {
    Decision out{};
    if (req.reduced_motion || req.intensity <= 0.0f) return out;
    // Prune timestamps older than 1.0 s wall-clock (turbo-proof).
    usize write = 0u;
    for (usize i = 0u; i < m_count; ++i) {
        if (req.wall_clock_sec - m_times[i] < 1.0) m_times[write++] = m_times[i];
    }
    m_count = write;
    out.window_count = static_cast<u32>(m_count);
    if (m_count >= kMaxFlashesPerSec) return out;

    const f32 red = RedShare(req.color);
    const f32 area = std::clamp(req.area_ratio, 0.0f, kMaxFlashArea);
    f32 inten = std::clamp(req.intensity, 0.0f, 1.0f);
    if (red > kMaxRedShare) inten *= kMaxRedShare / red;
    m_times[m_count++] = req.wall_clock_sec;
    out.allowed = true;
    out.clamped_area = area;
    out.clamped_intensity = inten;
    out.window_count = static_cast<u32>(m_count);
    return out;
}

void FlashGovernor::Reset() noexcept {
    m_times.fill(0.0);
    m_count = 0u;
}

void ParticlePool::Init(usize max_particles) noexcept {
    const usize rounded = ((max_particles + kBlockLanes - 1u) / kBlockLanes) * kBlockLanes;
    m_capacity = rounded;
    m_blocks.assign(rounded / kBlockLanes, ParticleBlock8{});
    m_attrs.assign(rounded, RenderAttr{});
    m_dead.resize(rounded);
    m_alive_a.resize(rounded);
    m_alive_b.resize(rounded);
    Clear();
}

void ParticlePool::InitForPreset(QualityPreset preset) noexcept {
    switch (preset) {
    case QualityPreset::Vanilla:
        Init(0u);
        return;
    case QualityPreset::Classic:
        Init(kClassicMaxParticles);
        return;
    case QualityPreset::Modern:
        Init(kModernMaxParticles);
        return;
    case QualityPreset::Diorama:
        Init(kDioramaMaxParticles);
        return;
    }
}

void ParticlePool::Clear() noexcept {
    for (auto& blk : m_blocks) blk = ParticleBlock8{};
    for (auto& attr : m_attrs) attr = RenderAttr{};
    for (usize i = 0u; i < m_capacity; ++i) m_dead[i] = static_cast<u32>(m_capacity - 1u - i);
    m_dead_top = m_capacity;
    m_live_count = 0u;
    m_tick = 0u;
    m_accum_sec = 0.0f;
}

void ParticlePool::ResetEpoch() noexcept {
    ++m_epoch;
    for (auto& blk : m_blocks) {
        std::fill(std::begin(blk.prev_dx), std::end(blk.prev_dx), i16{0});
        std::fill(std::begin(blk.prev_dy), std::end(blk.prev_dy), i16{0});
        std::fill(std::begin(blk.prev_dz), std::end(blk.prev_dz), i16{0});
    }
    for (usize i = 0u; i < m_live_count; ++i) {
        const u32 slot = m_alive_a[i];
        const auto& blk = m_blocks[slot / kBlockLanes];
        const usize lane = slot % kBlockLanes;
        m_attrs[slot].prev_vx = blk.vel_x[lane];
        m_attrs[slot].prev_vy = blk.vel_y[lane];
        m_attrs[slot].prev_vz = blk.vel_z[lane];
    }
}

u32 ParticlePool::Spawn(const SpawnParams& params) noexcept {
    if (m_dead_top == 0u || m_capacity == 0u) return UINT32_MAX;
    const u32 slot = m_dead[--m_dead_top];
    const usize b = slot / kBlockLanes;
    const usize lane = slot % kBlockLanes;
    auto& blk = m_blocks[b];
    blk.pos_x[lane] = params.pos.x;
    blk.pos_y[lane] = params.pos.y;
    blk.pos_z[lane] = params.pos.z;
    blk.vel_x[lane] = params.vel.x;
    blk.vel_y[lane] = params.vel.y;
    blk.vel_z[lane] = params.vel.z;
    blk.spin[lane] = params.spin;
    blk.age[lane] = 0u;
    blk.life[lane] = std::max<u16>(params.life_ticks, 1u);
    blk.size[lane] = params.size_unorm;
    blk.rot[lane] = params.rot_unorm;
    blk.color[lane] = params.color_rgba;
    blk.flags[lane] = PackParticleFlags(params.kind, ParticleState::Airborne, params.traits);
    blk.seed[lane] =
        static_cast<u16>(SpawnKeyHash(params.effect_salt, params.emitter_slot, m_tick, params.spawn_ordinal));
    blk.emitter_slot[lane] = params.emitter_slot;
    blk.prev_dx[lane] = 0;
    blk.prev_dy[lane] = 0;
    blk.prev_dz[lane] = 0;
    blk.aux[lane] = params.aux_unorm;

    m_attrs[slot] = RenderAttr{
        .prev_vx = params.vel.x,
        .prev_vy = params.vel.y,
        .prev_vz = params.vel.z,
        .material_slot = params.material_slot,
        .mesh_index = params.mesh_index,
        .soft_dist = params.soft_dist,
        .flipbook_phase = 0u,
        .contact_cooldown = 0u,
    };
    m_alive_a[m_live_count++] = slot;
    return slot;
}

void ParticlePool::StepFixedTick(const StepEnv& env) noexcept {
    if (m_capacity == 0u || m_live_count == 0u) {
        ++m_tick;
        return;
    }
    const SimIsa active = env.isa == SimIsa::Auto ? ResolveActiveSimIsa() : env.isa;
    for (usize i = 0u; i < m_live_count; ++i) {
        const u32 slot = m_alive_a[i];
        const auto& blk = m_blocks[slot / kBlockLanes];
        const usize lane = slot % kBlockLanes;
        m_attrs[slot].prev_vx = blk.vel_x[lane];
        m_attrs[slot].prev_vy = blk.vel_y[lane];
        m_attrs[slot].prev_vz = blk.vel_z[lane];
        if (m_attrs[slot].contact_cooldown > 0u) --m_attrs[slot].contact_cooldown;
    }

    StepEnv tick_env = env;
    tick_env.tick = m_tick;
    for (auto& blk : m_blocks) {
        switch (active) {
#if VFX_SIMD_X86_ATTR
        case SimIsa::Avx2:
            StepBlockAvx2(blk, tick_env);
            break;
        case SimIsa::Sse2:
            StepBlockSse2(blk, tick_env);
            break;
#endif
        default:
            StepBlockScalar(blk, tick_env);
            break;
        }
    }
    CompactAliveList();
    ++m_tick;
}

usize ParticlePool::StepFrame(f32 frame_dt_sec, const StepEnv& env) noexcept {
    if (m_capacity == 0u || !(frame_dt_sec > 0.0f)) return 0u;
    m_accum_sec += std::min(frame_dt_sec, kMaxFrameDtSec);
    usize steps = 0u;
    while (m_accum_sec >= kFixedDtSec && steps < kMaxCatchUpSubsteps) {
        StepFixedTick(env);
        m_accum_sec -= kFixedDtSec;
        ++steps;
    }
    return steps;
}

FVec3 ParticlePool::InterpolatedPos(u32 slot, f32 alpha) const noexcept {
    if (slot >= m_capacity) return FVec3{};
    const auto& blk = m_blocks[slot / kBlockLanes];
    const usize lane = slot % kBlockLanes;
    const auto& attr = m_attrs[slot];
    const f32 s = std::clamp(alpha, 0.0f, 1.0f);
    const f32 s2 = s * s;
    const f32 s3 = s2 * s;
    const f32 h00 = 2.0f * s3 - 3.0f * s2 + 1.0f;
    const f32 h10 = s3 - 2.0f * s2 + s;
    const f32 h01 = -2.0f * s3 + 3.0f * s2;
    const f32 h11 = s3 - s2;
    const f32 p1x = FromQ16(blk.pos_x[lane]);
    const f32 p1y = FromQ16(blk.pos_y[lane]);
    const f32 p1z = FromQ16(blk.pos_z[lane]);
    const f32 p0x = p1x - FromQ12(blk.prev_dx[lane]);
    const f32 p0y = p1y - FromQ12(blk.prev_dy[lane]);
    const f32 p0z = p1z - FromQ12(blk.prev_dz[lane]);
    const f32 v0x = FromQ8(attr.prev_vx);
    const f32 v0y = FromQ8(attr.prev_vy);
    const f32 v0z = FromQ8(attr.prev_vz);
    const f32 v1x = FromQ8(blk.vel_x[lane]);
    const f32 v1y = FromQ8(blk.vel_y[lane]);
    const f32 v1z = FromQ8(blk.vel_z[lane]);
    const f32 rx = h00 * p0x + h10 * kFixedDtSec * v0x + h01 * p1x + h11 * kFixedDtSec * v1x;
    const f32 ry = h00 * p0y + h10 * kFixedDtSec * v0y + h01 * p1y + h11 * kFixedDtSec * v1y;
    const f32 rz = h00 * p0z + h10 * kFixedDtSec * v0z + h01 * p1z + h11 * kFixedDtSec * v1z;
    return FVec3{
        ClampHermiteAxis(p0x, p1x, v0x, v1x, kFixedDtSec, rx),
        ClampHermiteAxis(p0y, p1y, v0y, v1y, kFixedDtSec, ry),
        ClampHermiteAxis(p0z, p1z, v0z, v1z, kFixedDtSec, rz),
    };
}

SortSplit ParticlePool::BuildSortedInstances(FVec3 camera_pos, FVec3 camera_fwd, f32 focal_px, f32 crisp_px_limit,
                                             std::span<GpuInstance> out_instances, std::span<u32> scratch_slots,
                                             std::span<f32> scratch_depth) const noexcept {
    SortSplit split{};
    const usize n = std::min({m_live_count, out_instances.size(), scratch_slots.size(), scratch_depth.size()});
    if (n == 0u) return split;
    for (usize i = 0u; i < n; ++i) {
        const u32 slot = m_alive_a[i];
        const auto& blk = m_blocks[slot / kBlockLanes];
        const usize lane = slot % kBlockLanes;
        const f32 dx = FromQ16(blk.pos_x[lane]) - camera_pos.x;
        const f32 dy = FromQ16(blk.pos_y[lane]) - camera_pos.y;
        const f32 dz = FromQ16(blk.pos_z[lane]) - camera_pos.z;
        scratch_slots[i] = slot;
        scratch_depth[i] = dx * camera_fwd.x + dy * camera_fwd.y + dz * camera_fwd.z;
    }
    // Back-to-front order (descending view depth) for unified premultiplied pass.
    for (usize i = 1u; i < n; ++i) {
        const u32 key_slot = scratch_slots[i];
        const f32 key_d = scratch_depth[i];
        usize j = i;
        while (j > 0u && scratch_depth[j - 1u] < key_d) {
            scratch_slots[j] = scratch_slots[j - 1u];
            scratch_depth[j] = scratch_depth[j - 1u];
            --j;
        }
        scratch_slots[j] = key_slot;
        scratch_depth[j] = key_d;
    }
    for (usize i = 0u; i < n; ++i) {
        const u32 slot = scratch_slots[i];
        const auto& blk = m_blocks[slot / kBlockLanes];
        const usize lane = slot % kBlockLanes;
        const f32 depth = std::max(scratch_depth[i], 0.1f);
        const f32 world_size = static_cast<f32>(blk.size[lane]) * (1.0f / 65535.0f);
        const f32 proj_px = world_size * focal_px / depth;
        if (proj_px <= crisp_px_limit || UnpackTraits(blk.flags[lane]).Has(ParticleTrait::CrispFullRes)) {
            ++split.crisp_count;
        } else {
            ++split.large_count;
        }
        out_instances[i] = GpuInstance{
            .x = FromQ16(blk.pos_x[lane]),
            .y = FromQ16(blk.pos_y[lane]),
            .z = FromQ16(blk.pos_z[lane]),
            .uv0 = 0u,
            .uv1 = 0u,
            .uv2 = 65535u,
            .uv3 = 65535u,
            .size_x = blk.size[lane],
            .size_y = blk.size[lane],
            .rot = blk.rot[lane],
            .mesh_index = m_attrs[slot].mesh_index,
            .color_rgba = blk.color[lane],
        };
    }
    return split;
}

u32 ParticlePool::DeterministicDigest(std::span<u32> scratch_indices) const noexcept {
    const usize n = std::min(m_live_count, scratch_indices.size());
    for (usize i = 0u; i < n; ++i) scratch_indices[i] = m_alive_a[i];
    std::sort(scratch_indices.begin(), scratch_indices.begin() + static_cast<core::isize>(n),
              [this](u32 a, u32 b) noexcept {
                  const auto& ba = m_blocks[a / kBlockLanes];
                  const auto& bb = m_blocks[b / kBlockLanes];
                  const usize la = a % kBlockLanes;
                  const usize lb = b % kBlockLanes;
                  if (ba.seed[la] != bb.seed[lb]) return ba.seed[la] < bb.seed[lb];
                  if (ba.emitter_slot[la] != bb.emitter_slot[lb]) return ba.emitter_slot[la] < bb.emitter_slot[lb];
                  return a < b;
              });
    u32 hash = 0x811C9DC5u;
    std::array<i32, 8u> rec{};
    for (usize i = 0u; i < n; ++i) {
        const u32 slot = scratch_indices[i];
        const auto& blk = m_blocks[slot / kBlockLanes];
        const usize lane = slot % kBlockLanes;
        rec[0] = blk.pos_x[lane];
        rec[1] = blk.pos_y[lane];
        rec[2] = blk.pos_z[lane];
        rec[3] = (static_cast<i32>(static_cast<u16>(blk.vel_x[lane])) << 16) |
                 static_cast<i32>(static_cast<u16>(blk.vel_y[lane]));
        rec[4] = (static_cast<i32>(static_cast<u16>(blk.vel_z[lane])) << 16) |
                 static_cast<i32>(static_cast<u16>(blk.rot[lane]));
        rec[5] = static_cast<i32>(blk.age[lane]) | (static_cast<i32>(blk.life[lane]) << 16);
        rec[6] = static_cast<i32>(blk.flags[lane]);
        rec[7] = static_cast<i32>(blk.seed[lane]) | (static_cast<i32>(blk.emitter_slot[lane]) << 16);
        hash = XxHash32(std::as_bytes(std::span{rec}), hash);
    }
    return hash;
}

void ParticlePool::KillSlot(u32 slot) noexcept {
    if (slot >= m_capacity) return;
    auto& blk = m_blocks[slot / kBlockLanes];
    const usize lane = slot % kBlockLanes;
    blk.flags[lane] = SetPackedState(blk.flags[lane], ParticleState::Dead);
}

void ParticlePool::CompactAliveList() noexcept {
    usize write = 0u;
    for (usize i = 0u; i < m_live_count; ++i) {
        const u32 slot = m_alive_a[i];
        const auto& blk = m_blocks[slot / kBlockLanes];
        const usize lane = slot % kBlockLanes;
        if (UnpackState(blk.flags[lane]) == ParticleState::Dead) {
            m_dead[m_dead_top++] = slot;
        } else {
            m_alive_b[write++] = slot;
        }
    }
    m_alive_a.swap(m_alive_b);
    m_live_count = write;
}

} // namespace vfx
