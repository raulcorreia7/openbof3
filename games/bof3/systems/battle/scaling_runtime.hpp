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
    bool loaded_from_vfs = false;
    bool vanilla_caps = false;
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
