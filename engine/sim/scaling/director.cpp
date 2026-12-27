#include <engine/sim/scaling/director.hpp>

#include <algorithm>

namespace sim::scaling {
void DragonApTurnState::Reset() noexcept {
    phase = DragonApTurnPhase::Idle;
    round = -1;
    deferred_regen = 0;
    last_upkeep_cost = 0;
}

void DragonApTurnState::OnReverted(core::i32 current_round) noexcept {
    phase = DragonApTurnPhase::FormReverted;
    round = current_round;
    deferred_regen = 0;
    last_upkeep_cost = 0;
}

DragonApResolution DragonApTurnState::ResolveUpkeep(core::i32 current_round, core::i64 cur_ap, core::i64 base_upkeep,
                                                    core::i64 ap_delta) noexcept {
    if (HasResolvedRound(current_round)) {
        return {.upkeep_cost = last_upkeep_cost, .clear_regen_acc = false};
    }
    round = current_round;
    deferred_regen = 0;
    const core::i64 safe_ap = std::max<core::i64>(0, cur_ap);
    if (base_upkeep > 0 && safe_ap < base_upkeep) {
        phase = DragonApTurnPhase::Reverted;
        last_upkeep_cost = base_upkeep;
        return {.upkeep_cost = base_upkeep, .clear_regen_acc = true};
    }
    phase = DragonApTurnPhase::Handled;
    const core::i64 upkeep = std::max<core::i64>(0, base_upkeep);
    if (ap_delta > 0) {
        const core::i64 post_ap = std::max<core::i64>(0, safe_ap - upkeep);
        const core::i64 effective = upkeep + std::min(ap_delta, post_ap);
        last_upkeep_cost = effective;
        return {.upkeep_cost = effective, .clear_regen_acc = false};
    }
    if (ap_delta < 0) {
        const core::i64 net = upkeep + ap_delta;
        if (net > 0) {
            last_upkeep_cost = net;
            return {.upkeep_cost = net, .clear_regen_acc = false};
        }
        deferred_regen = net;
        last_upkeep_cost = 0;
        return {.upkeep_cost = 0, .clear_regen_acc = false};
    }
    last_upkeep_cost = upkeep;
    return {.upkeep_cost = upkeep, .clear_regen_acc = false};
}

DragonApRegenConsumeResult DragonApTurnState::ConsumeRegenHook(core::i32 current_round, bool mid_revert,
                                                               core::i64 base_value) noexcept {
    const bool reverted_round =
        round == current_round && (phase == DragonApTurnPhase::Reverted || phase == DragonApTurnPhase::FormReverted);
    if (mid_revert || reverted_round) {
        return {.handled = true, .clear_regen_acc = true, .value = base_value};
    }
    if (phase == DragonApTurnPhase::Handled && round == current_round) {
        const core::i64 deferred = deferred_regen;
        deferred_regen = 0;
        return {.handled = true, .clear_regen_acc = false, .value = base_value + deferred};
    }
    return {.handled = false, .clear_regen_acc = false, .value = base_value};
}

int EvalDirectorMomentumBonusPct(int stomp_streak) noexcept {
    constexpr int kMomentumPctPerStomp = 8;
    constexpr int kMomentumMaxPct = 24;
    if (stomp_streak <= 0) {
        return 0;
    }
    return std::min(stomp_streak * kMomentumPctPerStomp, kMomentumMaxPct);
}

void ResetDirectorDisabled(DragonTrialDirectorState& state) noexcept {
    state.active_tier = std::clamp(state.baseline_tier, kWorldTierMin, kWorldTierMax);
    state.phase = DirectorPhase::Disabled;
    state.stomp_streak = 0;
    state.struggle_streak = 0;
    state.cooldown_battles = 0;
    state.tension = 0;
    state.dungeon_chain = 0;
}

void EnterDirectorShift(DragonTrialDirectorState& state, int mode, int delta, DirectorPhase shift_phase,
                        const ScalingConfig* config) noexcept {
    const ScalingConfig& cfg = config != nullptr ? *config : ActiveScalingConfig();
    const int drift = cfg.Director(mode).max_drift;
    const int max_tier_cap = std::clamp(cfg.dragon_tier.max_tier, 1, kWorldTierMax);
    const int min_tier = drift > 0 ? std::max(kWorldTierMin, state.baseline_tier - drift) : kWorldTierMin;
    const int max_tier = drift > 0 ? std::min(max_tier_cap, state.baseline_tier + drift) : max_tier_cap;
    state.active_tier = std::clamp(state.active_tier + delta, min_tier, max_tier);
    state.phase = shift_phase;
    state.stomp_streak = 0;
    state.struggle_streak = 0;
    state.tension = 0;
    state.cooldown_battles = kDirectorCooldownBattles;
}

void EnterDirectorShift(DragonTrialDirectorState& state, int delta, DirectorPhase shift_phase) noexcept {
    EnterDirectorShift(state, kDirectorOff, delta, shift_phase, nullptr);
}

bool IsCleanStompSample(const DirectorBattleSample& sample) noexcept {
    return sample.turns <= kDirectorStompTurnsMax && sample.avg_party_hp_pct >= kDirectorStompHpMinPct &&
           sample.ko_count == 0 && !sample.party_wiped;
}

bool IsGruelingWinSample(const DirectorBattleSample& sample) noexcept {
    constexpr int kDirectorBossGruelingTurnsMin = 16;
    const int turns_limit = sample.is_boss ? kDirectorBossGruelingTurnsMin : kDirectorGruelingTurnsMin;
    return sample.ko_count >= kDirectorGruelingKoMin || sample.avg_party_hp_pct < kDirectorGruelingHpMaxPct ||
           sample.turns >= turns_limit;
}

int EvalDirectorBattleDelta(const DirectorBattleSample& sample) noexcept {
    constexpr int kStrongStompDelta = 30;
    constexpr int kCleanWinDelta = 20;
    constexpr int kGruelingDelta = -30;
    constexpr int kStrainDelta = -15;
    constexpr int kCleanWinTurnsMax = 5;
    constexpr int kCleanWinHpMinPct = 80;
    constexpr int kStrainHpMaxPct = 45;
    constexpr int kApAttritionMaxPct = 20;
    constexpr int kApAttritionHpMaxPct = 60;
    if (IsCleanStompSample(sample)) {
        return kStrongStompDelta;
    }
    if (sample.turns <= kCleanWinTurnsMax && sample.avg_party_hp_pct >= kCleanWinHpMinPct && sample.ko_count == 0 &&
        !sample.party_wiped) {
        return kCleanWinDelta;
    }
    if (IsGruelingWinSample(sample)) {
        return kGruelingDelta;
    }
    const bool ap_attrition =
        sample.avg_party_ap_pct <= kApAttritionMaxPct && sample.avg_party_hp_pct < kApAttritionHpMaxPct;
    if (sample.ko_count == 1 || sample.avg_party_hp_pct < kStrainHpMaxPct || ap_attrition) {
        return kStrainDelta;
    }
    return 0;
}

namespace {

[[nodiscard]] int ComputeCombinedBattleDelta(const DirectorBattleSample& sample, const DirectorModeTuning& tuning,
                                             int dungeon_chain) noexcept {
    constexpr int kBossCleanHpMinPct = 65;
    const int base_delta = EvalDirectorBattleDelta(sample);
    const int boss_bonus = (sample.is_boss && sample.ko_count == 0 && sample.avg_party_hp_pct >= kBossCleanHpMinPct)
                               ? tuning.boss_clean_delta
                               : 0;
    const bool hit_chain_step = base_delta >= 0 && tuning.chain_step_battles > 0 && dungeon_chain > 0 &&
                                (dungeon_chain % tuning.chain_step_battles) == 0;
    const int chain_bonus = hit_chain_step ? tuning.chain_tension_bonus : 0;
    if (base_delta < 0 && boss_bonus == 0) {
        return base_delta;
    }
    return std::max(0, base_delta) + boss_bonus + chain_bonus;
}

} // namespace

void ApplyDirectorBattleOutcome(DragonTrialDirectorState& state, int mode, const DirectorBattleSample& sample,
                                const ScalingConfig* config) noexcept {
    constexpr int kDirectorReliefThreshold = -60;
    if (sample.party_wiped || sample.escaped_struggle) {
        state.dungeon_chain = 0;
        EnterDirectorShift(state, mode, -1, DirectorPhase::Relief, config);
        return;
    }
    ++state.dungeon_chain;
    const DirectorModeTuning& tuning = (config != nullptr ? *config : ActiveScalingConfig()).Director(mode);
    const int delta = ComputeCombinedBattleDelta(sample, tuning, state.dungeon_chain);
    if (delta > 0) {
        state.struggle_streak = 0;
        if (IsCleanStompSample(sample)) {
            ++state.stomp_streak;
        }
        state.tension = std::max(0, state.tension) + delta;
        if (state.tension >= tuning.escalate_tension || state.stomp_streak >= tuning.stomp_threshold) {
            EnterDirectorShift(state, mode, 1, DirectorPhase::Escalating, config);
            return;
        }
        state.phase = DirectorPhase::Steady;
        return;
    }
    if (delta < 0) {
        state.stomp_streak = 0;
        if (IsGruelingWinSample(sample)) {
            ++state.struggle_streak;
        }
        state.tension = std::min(0, state.tension) + delta;
        if (state.tension <= kDirectorReliefThreshold || state.struggle_streak >= kDirectorGruelingStreakThreshold) {
            EnterDirectorShift(state, mode, -1, DirectorPhase::Relief, config);
            return;
        }
        state.phase = DirectorPhase::Steady;
        return;
    }
    state.stomp_streak = 0;
    state.struggle_streak = 0;
    state.tension /= 2;
    state.phase = DirectorPhase::Steady;
}

void StepDragonTrialDirector(DragonTrialDirectorState& state, int mode, const DirectorBattleSample& sample,
                             const ScalingConfig* config) noexcept {
    if (mode <= kDirectorOff || mode > kMaxDirectorMode) {
        ResetDirectorDisabled(state);
        return;
    }
    if (sample.is_scripted) {
        return;
    }
    if (state.phase == DirectorPhase::Disabled) {
        state.active_tier = std::clamp(state.baseline_tier, kWorldTierMin, kWorldTierMax);
        state.phase = DirectorPhase::Calibrating;
    }
    if (sample.party_wiped) {
        state.cooldown_battles = 0;
        ApplyDirectorBattleOutcome(state, mode, sample, config);
        return;
    }
    if (state.cooldown_battles > 0) {
        --state.cooldown_battles;
        state.phase = (state.cooldown_battles == 0) ? DirectorPhase::Steady : DirectorPhase::Cooldown;
        return;
    }
    ApplyDirectorBattleOutcome(state, mode, sample, config);
}

void OnDirectorPartyRest(DragonTrialDirectorState& state, int mode, const ScalingConfig* config) noexcept {
    if (mode <= kDirectorOff || mode > kMaxDirectorMode) {
        ResetDirectorDisabled(state);
        return;
    }
    state.dungeon_chain = 0;
    state.stomp_streak = 0;
    state.tension = std::min(state.tension, 0);
    const DirectorModeTuning& tuning = (config != nullptr ? *config : ActiveScalingConfig()).Director(mode);
    if (state.active_tier > state.baseline_tier && tuning.rest_relax_steps > 0) {
        state.active_tier = std::max(state.baseline_tier, state.active_tier - tuning.rest_relax_steps);
        state.phase = DirectorPhase::Relief;
    }
}

void OnDirectorChapterChange(DragonTrialDirectorState& state, int mode, const ScalingConfig* config) noexcept {
    (void)config;
    if (mode <= kDirectorOff || mode > kMaxDirectorMode) {
        ResetDirectorDisabled(state);
        return;
    }
    state.dungeon_chain = 0;
    state.stomp_streak = 0;
    state.struggle_streak = 0;
    state.tension = 0;
    state.cooldown_battles = 0;
    if (state.active_tier > state.baseline_tier) {
        --state.active_tier;
    } else if (state.active_tier < state.baseline_tier) {
        ++state.active_tier;
    }
    state.phase = DirectorPhase::Calibrating;
}

} // namespace sim::scaling
