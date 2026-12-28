#pragma once

// Runtime performance and fluidity configuration with strict deterministic/vanilla clamping.
// All non-vanilla presentation and async-background optimizations are forced OFF when
// deterministic_mode or vanilla_mode is enabled.

#include <engine/core/scalars.hpp>

#include <algorithm>

namespace core {

struct RuntimePerfConfig {
    static constexpr u32 kDefaultPresentHz = 60u;
    static constexpr u32 kMinPresentHz = 30u;
    static constexpr u32 kMaxPresentHz = 1000u;
    static constexpr u32 kDefaultFluidHz = 120u;
    static constexpr usize kDefaultCacheBudgetBytes = usize{16} * kBytesPerMiB;
    static constexpr u64 kLowRamThresholdMb = 2048u;
    static constexpr u64 kMidRamThresholdMb = 4096u;
    static constexpr u64 kHighRamThresholdMb = 8192u;
    static constexpr usize kLowRamBudgetBytes = usize{4} * kBytesPerMiB;
    static constexpr usize kMidRamBudgetBytes = usize{16} * kBytesPerMiB;
    static constexpr usize kHighRamBudgetBytes = usize{32} * kBytesPerMiB;
    static constexpr usize kAbundantRamBudgetBytes = usize{64} * kBytesPerMiB;

    // Master safety gates: when either is true, effective() forces all non-vanilla toggles OFF.
    bool deterministic_mode = false;
    bool vanilla_mode = false;

    // Non-vanilla fluidity & async background toggles (opt-in at runtime).
    bool high_hz_interpolation = false;
    bool late_latch_input = false;
    bool async_save_compression = false;
    bool predictive_prefetch = false;
    bool mod_live_reload = false;

    // Target presentation refresh rate when high_hz_interpolation is active.
    u32 present_hz = kDefaultPresentHz;

    // Bounded memory budgets (active in all modes to lower RAM/VRAM footprint).
    usize lru_cache_budget_bytes = kDefaultCacheBudgetBytes;
    usize texture_cache_budget_bytes = kDefaultCacheBudgetBytes;

    // Hardware-aware default cache byte budget based on detected system RAM (in MiB, e.g. SDL_GetSystemRAM()):
    //   - 0 MiB (unknown/headless): conservative 16 MiB
    //   - <= 2048 MiB (RPi3 / 1-2 GB SBC): tight 4 MiB
    //   - <= 4096 MiB (4 GB low-RAM system): 16 MiB
    //   - <= 8192 MiB (8 GB handheld/laptop): 32 MiB
    //   - >  8192 MiB (Steam Deck 16 GB / desktop): generous 64 MiB
    [[nodiscard]] static constexpr usize DefaultCacheBudgetForRamMb(u64 system_ram_mb) noexcept {
        if (system_ram_mb == 0u) return kDefaultCacheBudgetBytes;
        if (system_ram_mb <= kLowRamThresholdMb) return kLowRamBudgetBytes;
        if (system_ram_mb <= kMidRamThresholdMb) return kMidRamBudgetBytes;
        if (system_ram_mb <= kHighRamThresholdMb) return kHighRamBudgetBytes;
        return kAbundantRamBudgetBytes;
    }

    constexpr void ApplySystemRamBudget(u64 system_ram_mb) noexcept {
        const usize budget = DefaultCacheBudgetForRamMb(system_ram_mb);
        lru_cache_budget_bytes = budget;
        texture_cache_budget_bytes = budget;
    }

    [[nodiscard]] constexpr RuntimePerfConfig WithSystemRamMb(u64 system_ram_mb) const noexcept {
        RuntimePerfConfig out = *this;
        out.ApplySystemRamBudget(system_ram_mb);
        return out;
    }

    [[nodiscard]] constexpr RuntimePerfConfig Effective() const noexcept {
        RuntimePerfConfig out = *this;
        if (out.deterministic_mode || out.vanilla_mode) {
            out.high_hz_interpolation = false;
            out.late_latch_input = false;
            out.async_save_compression = false;
            out.predictive_prefetch = false;
            out.mod_live_reload = false;
            out.present_hz = kDefaultPresentHz;
        }
        if (out.present_hz < kMinPresentHz) out.present_hz = kDefaultPresentHz;
        out.present_hz = std::min(out.present_hz, kMaxPresentHz);
        return out;
    }

    [[nodiscard]] static constexpr RuntimePerfConfig Deterministic() noexcept {
        RuntimePerfConfig cfg{};
        cfg.deterministic_mode = true;
        return cfg.Effective();
    }

    [[nodiscard]] static constexpr RuntimePerfConfig Fluid(u32 hz = kDefaultFluidHz) noexcept {
        RuntimePerfConfig cfg{};
        cfg.high_hz_interpolation = true;
        cfg.late_latch_input = true;
        cfg.async_save_compression = true;
        cfg.predictive_prefetch = true;
        cfg.mod_live_reload = true;
        cfg.present_hz = hz;
        return cfg.Effective();
    }
};

} // namespace core
