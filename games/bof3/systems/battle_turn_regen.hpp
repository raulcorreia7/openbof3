#pragma once

// Opt-in battle turn HP/AP regeneration and drain with INT/DEF soft-cap curves,
// party edge scaling, fixed-point fractional accumulation, and EventBus emission.

#include <bof3/systems/stats.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/scaling_math.hpp>

#include <algorithm>
#include <entt/entity/registry.hpp>
#include <limits>

namespace bof3::systems {

inline constexpr u64 kTurnRegenBaseBp = 200u;
inline constexpr u64 kTurnRegenApBaseBp = 225u;
inline constexpr i64 kTurnRegenStatSoftCap = 200;
inline constexpr u64 kTurnRegenStatDivisor = 2u;
inline constexpr u64 kTurnRegenFixedPointScale = 10000u;
inline constexpr i64 kTurnRegenPercentScale = 100;
inline constexpr i64 kTurnRegenHalfPercent = 50;
inline constexpr i64 kTurnRegenPartyEdgeMaxPct = 10;
inline constexpr i64 kTurnRegenPecoRegenPct = 110;
inline constexpr i64 kTurnRegenPecoDrainPct = 90;
inline constexpr i64 kTurnRegenHpDrainFloor = 1;
inline constexpr i64 kTurnRegenApDrainFloor = 0;
inline constexpr i64 kTurnRegenSentinelVital = 65535;

// Optional EnTT component representing an active Dragon form requiring per-turn AP upkeep.
struct DragonFormState {
    bool active = false;
    bool reverting = false;
    i64 ap_upkeep_cost = 0;
};

struct DragonUpkeepResult {
    i64 ap_spent = 0;
    bool reverted = false;
};

[[nodiscard]] inline bool IsDragonReverting(const entt::registry& reg, entt::entity actor) noexcept {
    const auto* dragon = reg.try_get<DragonFormState>(actor);
    return dragon != nullptr && dragon->reverting;
}

// Runs strictly BEFORE ApplyTurnRegen: single AP subtraction with zero underflow.
[[nodiscard]] inline DragonUpkeepResult StepDragonFormUpkeep(entt::registry& reg, entt::entity actor) noexcept {
    DragonUpkeepResult res{};
    if (actor == entt::null || !reg.valid(actor)) return res;
    auto* form = reg.try_get<DragonFormState>(actor);
    auto* vitals = reg.try_get<Vitals>(actor);
    if (form == nullptr || vitals == nullptr || !form->active || form->reverting) return res;
    const i64 cost = std::max<i64>(0, form->ap_upkeep_cost);
    if (cost == 0) return res;
    if (vitals->ap < cost) {
        form->active = false;
        form->reverting = true;
        res.reverted = true;
        return res;
    }
    reg.patch<Vitals>(actor, [cost](Vitals& v) { v.ap -= cost; });
    res.ap_spent = cost;
    return res;
}

// Optional EnTT tag identifying combatants with the natural 110%/90% HP regen factor.
struct HasNaturalRegenBonus {};

// Per-entity fixed-point fractional accumulator owned by EnTT (zero globals).
struct TurnRegenAccumulator {
    u64 hp_rem = 0u;
    u64 ap_rem = 0u;
    i8 last_sign = 0;
};

struct BattleTurnRegenConfig {
    bool enabled = false;
    i32 percent = 0;
};

struct TurnRegenEvent {
    entt::entity actor = entt::null;
    i64 hp_delta = 0;
    i64 ap_delta = 0;
    u64 hp_rate_bp = 0u;
    u64 ap_rate_bp = 0u;
};

[[nodiscard]] constexpr i32 EvalTurnRegenPartyEdgePct(i32 setting_pct) noexcept {
    const i64 wide = static_cast<i64>(setting_pct);
    const i64 mag = wide < 0 ? -wide : wide;
    if (mag == 0) return 0;
    constexpr i64 kMax = std::numeric_limits<i64>::max();
    if (mag > (kMax - kTurnRegenHalfPercent) / kTurnRegenPartyEdgeMaxPct) {
        return static_cast<i32>(kTurnRegenPartyEdgeMaxPct);
    }
    const i64 edge = (mag * kTurnRegenPartyEdgeMaxPct + kTurnRegenHalfPercent) / kTurnRegenPercentScale;
    return static_cast<i32>(std::min<i64>(edge, kTurnRegenPartyEdgeMaxPct));
}

[[nodiscard]] constexpr u64 ApplyTurnRegenFactor(u64 rate_bp, i64 factor_pct) noexcept {
    if (rate_bp == 0u || factor_pct == kTurnRegenPercentScale) return rate_bp;
    if (factor_pct <= 0) return 0u;
    const auto factor = static_cast<u64>(factor_pct);
    constexpr u64 kMax = std::numeric_limits<u64>::max();
    const auto half = static_cast<u64>(kTurnRegenHalfPercent);
    if (rate_bp > (kMax - half) / factor) return kMax;
    return (rate_bp * factor + half) / static_cast<u64>(kTurnRegenPercentScale);
}

[[nodiscard]] constexpr u64 ComputeTurnRegenRateBp(bool is_hp, i64 raw_stat, bool is_party, i32 setting_pct,
                                                   bool has_natural_bonus = false) noexcept {
    const bool healing = setting_pct > 0;
    const i64 eff_stat = sim::SoftCap(std::max<i64>(0, raw_stat), kTurnRegenStatSoftCap);
    const u64 base_bp = is_hp ? kTurnRegenBaseBp : kTurnRegenApBaseBp;
    u64 rate_bp = base_bp + (static_cast<u64>(eff_stat) / kTurnRegenStatDivisor);
    if (!is_party) return rate_bp;

    const i32 edge = EvalTurnRegenPartyEdgePct(setting_pct);
    if (edge > 0) {
        const i64 edge_factor = healing ? (kTurnRegenPercentScale + edge) : (kTurnRegenPercentScale - edge);
        rate_bp = ApplyTurnRegenFactor(rate_bp, edge_factor);
    }
    if (is_hp && has_natural_bonus) {
        rate_bp = ApplyTurnRegenFactor(rate_bp, healing ? kTurnRegenPecoRegenPct : kTurnRegenPecoDrainPct);
    }
    return rate_bp;
}

[[nodiscard]] constexpr u64 EvalTurnRegenPerRoundFp(u64 max_val, u64 rate_bp, u64 mag_pct) noexcept {
    constexpr u64 kMax = std::numeric_limits<u64>::max();
    if (max_val == 0u || rate_bp == 0u || mag_pct == 0u) return 0u;
    const u64 scaled_max = (max_val > kMax / rate_bp) ? kMax : (max_val * rate_bp);
    const auto scale = static_cast<u64>(kTurnRegenPercentScale);
    const u64 q = scaled_max / scale;
    const u64 r = scaled_max % scale;
    if (q > kMax / mag_pct) return kMax;
    const u64 rem_term = (r > kMax / mag_pct) ? (kMax / scale) : ((r * mag_pct) / scale);
    const u64 prod = q * mag_pct;
    return (prod > kMax - rem_term) ? kMax : (prod + rem_term);
}

[[nodiscard]] constexpr i64 StepTurnRegenPool(u64& rem, u64 per_round_fp, i64 current, i64 max_val, bool healing,
                                              i64 drain_floor) noexcept {
    if (max_val <= 0 || max_val >= kTurnRegenSentinelVital || (healing && current >= max_val) ||
        (!healing && current <= drain_floor)) {
        rem = 0u;
        return 0;
    }
    u64 delta = (rem / kTurnRegenFixedPointScale) + (per_round_fp / kTurnRegenFixedPointScale);
    u64 next_rem = (rem % kTurnRegenFixedPointScale) + (per_round_fp % kTurnRegenFixedPointScale);
    if (next_rem >= kTurnRegenFixedPointScale) {
        ++delta;
        next_rem -= kTurnRegenFixedPointScale;
    }
    rem = next_rem;
    const auto room = static_cast<u64>(healing ? (max_val - current) : (current - drain_floor));
    const auto applied = static_cast<i64>(std::min(delta, room));
    return healing ? applied : -applied;
}

[[nodiscard]] inline TurnRegenEvent ApplyTurnRegen(entt::registry& reg, entt::entity actor,
                                                   const BattleTurnRegenConfig& cfg, bool is_party,
                                                   sim::EventBus* bus = nullptr) {
    TurnRegenEvent ev{.actor = actor};
    if (!cfg.enabled || cfg.percent == 0 || actor == entt::null || !reg.valid(actor)) return ev;
    const auto* resolved = reg.try_get<ResolvedAttributes>(actor);
    const auto* vitals = reg.try_get<Vitals>(actor);
    if (resolved == nullptr || vitals == nullptr || !vitals->Alive()) return ev;

    auto& acc = reg.get_or_emplace<TurnRegenAccumulator>(actor);
    const i8 sign = cfg.percent > 0 ? i8{1} : i8{-1};
    if (acc.last_sign != sign) {
        acc.hp_rem = 0u;
        acc.ap_rem = 0u;
        acc.last_sign = sign;
    }

    const bool healing = cfg.percent > 0;
    const auto mag_pct = static_cast<u64>(healing ? i64{cfg.percent} : -i64{cfg.percent});
    const bool has_bonus = reg.all_of<HasNaturalRegenBonus>(actor);
    ev.hp_rate_bp = ComputeTurnRegenRateBp(true, resolved->defense, is_party, cfg.percent, has_bonus);
    ev.ap_rate_bp = ComputeTurnRegenRateBp(false, resolved->intelligence, is_party, cfg.percent, false);

    const u64 hp_fp =
        EvalTurnRegenPerRoundFp(static_cast<u64>(std::max<i64>(0, resolved->max_hp)), ev.hp_rate_bp, mag_pct);
    const u64 ap_fp =
        EvalTurnRegenPerRoundFp(static_cast<u64>(std::max<i64>(0, resolved->max_ap)), ev.ap_rate_bp, mag_pct);
    ev.hp_delta = StepTurnRegenPool(acc.hp_rem, hp_fp, vitals->hp, resolved->max_hp, healing, kTurnRegenHpDrainFloor);
    ev.ap_delta = IsDragonReverting(reg, actor) ? 0
                                                : StepTurnRegenPool(acc.ap_rem, ap_fp, vitals->ap, resolved->max_ap,
                                                                    healing, kTurnRegenApDrainFloor);

    if (ev.hp_delta != 0 || ev.ap_delta != 0) {
        const i64 max_hp = resolved->max_hp;
        const i64 max_ap = resolved->max_ap;
        reg.patch<Vitals>(actor, [&ev, max_hp, max_ap](Vitals& v) {
            v.hp = std::clamp<i64>(v.hp + ev.hp_delta, kTurnRegenHpDrainFloor, max_hp);
            v.ap = std::clamp<i64>(v.ap + ev.ap_delta, kTurnRegenApDrainFloor, max_ap);
        });
        if (bus != nullptr) {
            bus->Emit<TurnRegenEvent>(ev);
        }
    }
    return ev;
}

} // namespace bof3::systems
