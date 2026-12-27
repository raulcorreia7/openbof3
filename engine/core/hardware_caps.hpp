#pragma once

// Universal runtime hardware, SIMD, GPU acceleration, and audio capability probing.
// Keeps core portable across desktop, handheld, mobile, headless, and software-rasterized hosts.

#include <engine/core/perf_config.hpp>
#include <engine/core/strings.hpp>

namespace core {

enum class CpuSimdLevel : u8 {
    Scalar = 0,
    Sse2,
    Ssse3,
    Sse42,
    Avx,
    Avx2,
    Avx2Fma,
    Avx512,
    Neon,
    WasmSimd128,
};

enum class GpuAcceleration : u8 {
    None = 0,
    Software,
    Integrated,
    Hardware,
};

struct CpuCapabilities {
    u32 logical_cores = 1u;
    u32 cache_line_bytes = 64u;
    u64 system_ram_mb = 0u;
    CpuSimdLevel simd_level = CpuSimdLevel::Scalar;
    bool has_sse2 = false;
    bool has_ssse3 = false;
    bool has_sse42 = false;
    bool has_avx = false;
    bool has_avx2 = false;
    bool has_fma = false;
    bool has_avx512f = false;
    bool has_neon = false;
    bool has_wasm_simd128 = false;
    bool jit_wx_allowed = true;
};

struct GpuCapabilities {
    Str driver_name;
    Str adapter_name;
    GpuAcceleration acceleration = GpuAcceleration::None;
    u32 api_major = 0u;
    u32 api_minor = 0u;
    bool supports_spirv = false;
    bool supports_dxil = false;
    bool supports_msl = false;
    bool supports_hdr_float = false;
    bool supports_depth_d32 = false;
    bool supports_r8_textures = false;
    bool supports_msaa_4x = false;
    bool supports_anisotropy = false;
    bool supports_compute = false;
    bool is_constrained = true;
};

struct AudioCapabilities {
    Str driver_name;
    bool hardware_output = false;
    u32 preferred_sample_rate = 48000u;
    u32 preferred_channels = 2u;
};

struct RuntimeCapabilities {
    CpuCapabilities cpu{};
    GpuCapabilities gpu{};
    AudioCapabilities audio{};
    bool has_av1_decoder = false;

    [[nodiscard]] bool ShouldUseConstrainedGraphics() const noexcept {
        return gpu.is_constrained || gpu.acceleration == GpuAcceleration::None ||
               gpu.acceleration == GpuAcceleration::Software;
    }

    [[nodiscard]] u32 RecommendedWorkerThreads() const noexcept;
    [[nodiscard]] usize RecommendedCacheBudgetBytes() const noexcept;
    [[nodiscard]] Str FormatSummary() const;
};

[[nodiscard]] CpuCapabilities ProbeCpuCapabilities() noexcept;
[[nodiscard]] const CpuCapabilities& CpuFeatures() noexcept;
[[nodiscard]] StrView CpuSimdLevelName(CpuSimdLevel level) noexcept;
[[nodiscard]] StrView GpuAccelerationName(GpuAcceleration accel) noexcept;
[[nodiscard]] bool IsSoftwareGpuDriverName(StrView name) noexcept;
[[nodiscard]] bool IsHandheldGpuAdapterName(StrView name, StrView driver = {}) noexcept;
[[nodiscard]] bool IsLowPowerIgpuAdapterName(StrView name, StrView driver = {}) noexcept;

} // namespace core
