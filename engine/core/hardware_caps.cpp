#include <engine/core/hardware_caps.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <thread>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
  #include <intrin.h>
#endif

namespace core::detail {
[[nodiscard]] u32 QueryHostCacheLineBytes() noexcept;
[[nodiscard]] u64 QueryHostRamMb() noexcept;
} // namespace core::detail

namespace core {

namespace {

constexpr u32 kMaxRecommendedWorkers = 16u;

void ProbeX86Simd(CpuCapabilities& out) noexcept {
#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
    __builtin_cpu_init();
    out.has_sse2 = __builtin_cpu_supports("sse2") != 0;
    out.has_ssse3 = __builtin_cpu_supports("ssse3") != 0;
    out.has_sse42 = __builtin_cpu_supports("sse4.2") != 0;
    out.has_avx = __builtin_cpu_supports("avx") != 0;
    out.has_avx2 = __builtin_cpu_supports("avx2") != 0;
    out.has_fma = __builtin_cpu_supports("fma") != 0;
    out.has_avx512f = __builtin_cpu_supports("avx512f") != 0;
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    int leaf0[4]{};
    __cpuid(leaf0, 0);
    if (leaf0[0] >= 1) {
        int leaf1[4]{};
        __cpuid(leaf1, 1);
        out.has_sse2 = (leaf1[3] & (1 << 26)) != 0;
        out.has_ssse3 = (leaf1[2] & (1 << 9)) != 0;
        out.has_sse42 = (leaf1[2] & (1 << 20)) != 0;
        const bool has_osxsave = (leaf1[2] & (1 << 27)) != 0;
        const bool cpu_avx = (leaf1[2] & (1 << 28)) != 0;
        const bool cpu_fma = (leaf1[2] & (1 << 12)) != 0;
        u64 xcr0 = 0u;
        if (has_osxsave) {
            xcr0 = _xgetbv(0);
        }
        const bool os_ymm = (xcr0 & 0x6u) == 0x6u;
        const bool os_zmm = (xcr0 & 0xE6u) == 0xE6u;
        out.has_avx = cpu_avx && os_ymm;
        out.has_fma = cpu_fma && os_ymm;
        if (leaf0[0] >= 7 && os_ymm) {
            int leaf7[4]{};
            __cpuidex(leaf7, 7, 0);
            out.has_avx2 = (leaf7[1] & (1 << 5)) != 0;
            out.has_avx512f = os_zmm && ((leaf7[1] & (1 << 16)) != 0);
        }
    }
#else
    (void)out;
#endif
}

[[nodiscard]] CpuSimdLevel ResolveHighestSimd(const CpuCapabilities& caps) noexcept {
    if (caps.has_avx512f) return CpuSimdLevel::Avx512;
    if (caps.has_avx2 && caps.has_fma) return CpuSimdLevel::Avx2Fma;
    if (caps.has_avx2) return CpuSimdLevel::Avx2;
    if (caps.has_avx) return CpuSimdLevel::Avx;
    if (caps.has_sse42) return CpuSimdLevel::Sse42;
    if (caps.has_ssse3) return CpuSimdLevel::Ssse3;
    if (caps.has_sse2) return CpuSimdLevel::Sse2;
    if (caps.has_neon) return CpuSimdLevel::Neon;
    if (caps.has_wasm_simd128) return CpuSimdLevel::WasmSimd128;
    return CpuSimdLevel::Scalar;
}

} // namespace

CpuCapabilities ProbeCpuCapabilities() noexcept {
    CpuCapabilities caps{};
    const u32 hw_threads = std::thread::hardware_concurrency();
    caps.logical_cores = std::max(1u, hw_threads);
    caps.cache_line_bytes = detail::QueryHostCacheLineBytes();
    caps.system_ram_mb = detail::QueryHostRamMb();

#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
    ProbeX86Simd(caps);
#elif defined(__aarch64__) || defined(_M_ARM64) || defined(__ARM_NEON) || defined(__ARM_NEON__)
    caps.has_neon = true;
#elif defined(__wasm_simd128__)
    caps.has_wasm_simd128 = true;
#endif

#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
    caps.jit_wx_allowed = false;
#else
    caps.jit_wx_allowed = true;
#endif

    caps.simd_level = ResolveHighestSimd(caps);
    return caps;
}

const CpuCapabilities& CpuFeatures() noexcept {
    static const CpuCapabilities k_caps = ProbeCpuCapabilities();
    return k_caps;
}

StrView CpuSimdLevelName(CpuSimdLevel level) noexcept {
    switch (level) {
    case CpuSimdLevel::Scalar:
        return "scalar";
    case CpuSimdLevel::Sse2:
        return "sse2";
    case CpuSimdLevel::Ssse3:
        return "ssse3";
    case CpuSimdLevel::Sse42:
        return "sse4.2";
    case CpuSimdLevel::Avx:
        return "avx";
    case CpuSimdLevel::Avx2:
        return "avx2";
    case CpuSimdLevel::Avx2Fma:
        return "avx2+fma";
    case CpuSimdLevel::Avx512:
        return "avx512";
    case CpuSimdLevel::Neon:
        return "neon";
    case CpuSimdLevel::WasmSimd128:
        return "wasm_simd128";
    }
    return "scalar";
}

StrView GpuAccelerationName(GpuAcceleration accel) noexcept {
    switch (accel) {
    case GpuAcceleration::None:
        return "none";
    case GpuAcceleration::Software:
        return "software";
    case GpuAcceleration::Integrated:
        return "integrated";
    case GpuAcceleration::Hardware:
        return "hardware";
    }
    return "none";
}

namespace {

[[nodiscard]] Str ToLowerAscii(StrView text) {
    Str lower(text);
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower;
}

[[nodiscard]] bool ContainsAnyToken(StrView lower_a, StrView lower_b, Span<const StrView> tokens) noexcept {
    return std::ranges::any_of(tokens, [&](StrView tok) {
        return (!lower_a.empty() && lower_a.find(tok) != StrView::npos) ||
               (!lower_b.empty() && lower_b.find(tok) != StrView::npos);
    });
}

} // namespace

bool IsSoftwareGpuDriverName(StrView name) noexcept {
    if (name.empty()) return false;
    const Str lower = ToLowerAscii(name);
    static constexpr std::array<StrView, 10> kSoftwareTokens{{
        "llvmpipe",
        "lavapipe",
        "swrast",
        "swiftshader",
        "softpipe",
        "warp",
        "microsoft basic render",
        "apple software",
        "dummy",
        "null",
    }};
    return ContainsAnyToken(lower, {}, kSoftwareTokens);
}

bool IsHandheldGpuAdapterName(StrView name, StrView driver) noexcept {
    if (name.empty() && driver.empty()) return false;
    const Str lower_name = ToLowerAscii(name);
    const Str lower_driver = ToLowerAscii(driver);
    static constexpr std::array<StrView, 10> kHandheldTokens{{
        "vangogh",
        "0405",
        "aerith",
        "sepia",
        "rembrandt",
        "phoenix",
        "hawk point",
        "780m",
        "680m",
        "z1 extreme",
    }};
    return ContainsAnyToken(lower_name, lower_driver, kHandheldTokens);
}

bool IsLowPowerIgpuAdapterName(StrView name, StrView driver) noexcept {
    if (name.empty() && driver.empty()) return false;
    const Str lower_name = ToLowerAscii(name);
    const Str lower_driver = ToLowerAscii(driver);
    static constexpr std::array<StrView, 5> kDiscreteExclusions{{
        "rtx",
        "gtx",
        "rx ",
        "arc(tm) a",
        "arc(tm) b",
    }};
    if (ContainsAnyToken(lower_name, lower_driver, kDiscreteExclusions)) return false;
    static constexpr std::array<StrView, 36> kLowPowerTokens{{
        "hd graphics",
        "uhd graphics",
        "iris",
        "xe graphics",
        "jasper lake",
        "alder lake",
        "celeron",
        "pentium",
        "raphael",
        "mendocino",
        "granite",
        "vega 3",
        "vega 6",
        "vega 8",
        "610m",
        "660m",
        "740m",
        "760m",
        "picasso",
        "dali",
        "renoir",
        "lucienne",
        "cezanne",
        "barcelo",
        "radeon(tm) graphics",
        "radeon graphics",
        "geforce gt ",
        "geforce mx",
        "mali",
        "adreno",
        "powervr",
        "videocore",
        "v3d",
        "panfrost",
        "lima",
        "etnaviv",
    }};
    return ContainsAnyToken(lower_name, lower_driver, kLowPowerTokens);
}

u32 RuntimeCapabilities::RecommendedWorkerThreads() const noexcept {
    const u32 cores = std::max(1u, cpu.logical_cores);
    if (cores <= 2u) return 1u;
    return std::min(cores - 1u, kMaxRecommendedWorkers);
}

usize RuntimeCapabilities::RecommendedCacheBudgetBytes() const noexcept {
    return RuntimePerfConfig::DefaultCacheBudgetForRamMb(cpu.system_ram_mb);
}

Str RuntimeCapabilities::FormatSummary() const {
    const StrView drv = gpu.driver_name.empty() ? StrView{"unavailable"} : StrView{gpu.driver_name};
    const StrView audio_drv = audio.driver_name.empty() ? StrView{"none"} : StrView{audio.driver_name};
    Str out = "host_caps cpu_cores=" + std::to_string(cpu.logical_cores) +
              " ram_mb=" + std::to_string(cpu.system_ram_mb) + " simd=" + Str{CpuSimdLevelName(cpu.simd_level)} +
              " jit_wx=" + (cpu.jit_wx_allowed ? "1" : "0") + " gpu_driver=" + Str{drv};
    if (!gpu.adapter_name.empty()) {
        out += " gpu_adapter=\"" + gpu.adapter_name + "\"";
    }
    out += " gpu_accel=" + Str{GpuAccelerationName(gpu.acceleration)} +
           " constrained=" + (ShouldUseConstrainedGraphics() ? "1" : "0") + " audio=" + Str{audio_drv} +
           " av1=" + (has_av1_decoder ? "1" : "0");
    return out;
}

} // namespace core
