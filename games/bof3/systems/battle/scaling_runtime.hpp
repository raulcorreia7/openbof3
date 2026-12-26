#pragma once

// Runtime bridge connecting engine sim::scaling (TOML config, DT 0..20, anti-sponge regen)
// to games/bof3 battle systems with optional uncapped i64 evaluation vs vanilla PS1 caps.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/scaling/config.hpp>
#include <engine/sim/scaling/formulas.hpp>

namespace bof3::battle {

struct ScalingRuntimeState {
    sim::scaling::ScalingConfig config = sim::scaling::DefaultScalingConfig();
    sim::scaling::ScaleCurve active_curve = sim::scaling::ScaleCurve::Balanced;
    ::core::i32 dragon_tier = 0;
    bool loaded_from_vfs = false;
    bool vanilla_caps = false;
};

// Single-shout / single-show crit latch for multi-target AoE actions.
struct AoeCritPresentationLatch {
    bool crit_presented = false;

    [[nodiscard]] constexpr bool Consume(bool is_crit) noexcept {
        if (!is_crit || crit_presented) return false;
        crit_presented = true;
        return true;
    }

    constexpr void Reset() noexcept { crit_presented = false; }
};

[[nodiscard]] ::core::Expected<ScalingRuntimeState, ::core::Str> LoadScalingConfigFromText(::core::StrView toml_text,
                                                                                           bool vanilla_caps = false);

[[nodiscard]] ::core::i64 EvaluateScaledEnemyStat(const ScalingRuntimeState& state, sim::scaling::EnemyStatKind kind,
                                                  ::core::i64 base_value, ::core::i32 base_level,
                                                  ::core::i32 effective_level, ::core::i32 world_tier,
                                                  sim::scaling::ScaleCurve curve, bool is_boss = false) noexcept;

[[nodiscard]] ::core::i64 EvaluateScaledTurnRegen(const ScalingRuntimeState& state, ::core::i64 max_pool,
                                                  sim::scaling::TurnRegenRequest req) noexcept;

} // namespace bof3::battle
