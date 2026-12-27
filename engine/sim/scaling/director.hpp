#pragma once

#include <engine/sim/scaling/config.hpp>

#include <cstdint>

namespace sim::scaling {
enum class DragonApTurnPhase : core::u8 {
    Idle = 0,
    Handled = 1,
    Reverted = 2,
    FormReverted = 3,
};

struct DragonApResolution {
    core::i64 upkeep_cost = 0;
    bool clear_regen_acc = false;
};

struct DragonApRegenConsumeResult {
    bool handled = false;
    bool clear_regen_acc = false;
    core::i64 value = 0;
};

struct DragonApTurnState {
    DragonApTurnPhase phase = DragonApTurnPhase::Idle;
    core::i32 round = -1;
    core::i64 deferred_regen = 0;
    core::i64 last_upkeep_cost = 0;

    [[nodiscard]] constexpr bool HasResolvedRound(core::i32 current_round) const noexcept {
        return round == current_round && (phase == DragonApTurnPhase::Handled || phase == DragonApTurnPhase::Reverted);
    }

    void Reset() noexcept;
    void OnReverted(core::i32 current_round) noexcept;
    DragonApResolution ResolveUpkeep(core::i32 current_round, core::i64 cur_ap, core::i64 base_upkeep,
                                     core::i64 ap_delta) noexcept;
    DragonApRegenConsumeResult ConsumeRegenHook(core::i32 current_round, bool mid_revert,
                                                core::i64 base_value) noexcept;
};

enum class DirectorPhase : core::u8 {
    Disabled = 0,
    Calibrating = 1,
    Steady = 2,
    Escalating = 3,
    Relief = 4,
    Cooldown = 5,
};

struct DirectorBattleSample {
    int turns = 0;
    int avg_party_hp_pct = kPercent;
    int avg_party_ap_pct = kPercent;
    int ko_count = 0;
    bool party_wiped = false;
    bool escaped_struggle = false;
    bool is_boss = false;
    bool is_scripted = false;
};

struct DragonTrialDirectorState {
    DirectorPhase phase = DirectorPhase::Disabled;
    int baseline_tier = kWorldTierNeutral;
    int active_tier = kWorldTierNeutral;
    int stomp_streak = 0;
    int struggle_streak = 0;
    int cooldown_battles = 0;
    int tension = 0;
    int dungeon_chain = 0;
};

[[nodiscard]] int EvalDirectorMomentumBonusPct(int stomp_streak) noexcept;
void ResetDirectorDisabled(DragonTrialDirectorState& state) noexcept;
void EnterDirectorShift(DragonTrialDirectorState& state, int mode, int delta, DirectorPhase shift_phase,
                        const ScalingConfig* config = nullptr) noexcept;
void EnterDirectorShift(DragonTrialDirectorState& state, int delta, DirectorPhase shift_phase) noexcept;
[[nodiscard]] bool IsCleanStompSample(const DirectorBattleSample& sample) noexcept;
[[nodiscard]] bool IsGruelingWinSample(const DirectorBattleSample& sample) noexcept;
[[nodiscard]] int EvalDirectorBattleDelta(const DirectorBattleSample& sample) noexcept;
void ApplyDirectorBattleOutcome(DragonTrialDirectorState& state, int mode, const DirectorBattleSample& sample,
                                const ScalingConfig* config = nullptr) noexcept;
void StepDragonTrialDirector(DragonTrialDirectorState& state, int mode, const DirectorBattleSample& sample,
                             const ScalingConfig* config = nullptr) noexcept;
void OnDirectorPartyRest(DragonTrialDirectorState& state, int mode, const ScalingConfig* config = nullptr) noexcept;
void OnDirectorChapterChange(DragonTrialDirectorState& state, int mode, const ScalingConfig* config = nullptr) noexcept;

} // namespace sim::scaling
