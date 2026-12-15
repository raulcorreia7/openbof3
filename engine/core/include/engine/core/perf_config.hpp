#pragma once

// Runtime performance and fluidity configuration with strict deterministic/vanilla clamping.
// All non-vanilla presentation and async-background optimizations are forced OFF when
// deterministic_mode or vanilla_mode is enabled.

#include <engine/core/types.hpp>

namespace engine::core {

using namespace engine::types;

struct RuntimePerfConfig {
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
    u32 present_hz = 60u;

    // Bounded memory budgets (active in all modes to lower RAM/VRAM footprint).
    usize lru_cache_budget_bytes = usize{16} * 1024 * 1024;
    usize texture_cache_budget_bytes = usize{16} * 1024 * 1024;

    [[nodiscard]] constexpr RuntimePerfConfig effective() const noexcept {
        RuntimePerfConfig out = *this;
        if (out.deterministic_mode || out.vanilla_mode) {
            out.high_hz_interpolation = false;
            out.late_latch_input = false;
            out.async_save_compression = false;
            out.predictive_prefetch = false;
            out.mod_live_reload = false;
            out.present_hz = 60u;
        }
        if (out.present_hz < 30u) out.present_hz = 60u;
        if (out.present_hz > 1000u) out.present_hz = 1000u;
        return out;
    }

    [[nodiscard]] static constexpr RuntimePerfConfig deterministic() noexcept {
        RuntimePerfConfig cfg{};
        cfg.deterministic_mode = true;
        return cfg.effective();
    }

    [[nodiscard]] static constexpr RuntimePerfConfig fluid(u32 hz = 120u) noexcept {
        RuntimePerfConfig cfg{};
        cfg.high_hz_interpolation = true;
        cfg.late_latch_input = true;
        cfg.async_save_compression = true;
        cfg.predictive_prefetch = true;
        cfg.mod_live_reload = true;
        cfg.present_hz = hz;
        return cfg.effective();
    }
};

} // namespace engine::core
