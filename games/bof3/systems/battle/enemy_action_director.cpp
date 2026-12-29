#include <bof3/systems/battle/enemy_action_director.hpp>
#include <engine/core/bytes.hpp>

#include <algorithm>
#include <limits>

namespace bof3::battle {
namespace {

using ::core::u16;

constexpr u32 kTicketStateMagic = 0x544B5445u; // "ETKT"
constexpr u16 kTicketStateVersion = 1u;
constexpr usize kTicketStateWireBytes =
    sizeof(u32) + sizeof(u16) + sizeof(u16) + sizeof(u32) + sizeof(u32) + kMaxTicketTrackedAllies;
constexpr i32 kMaxOffenseDebt = 8;

constexpr u8 kAutoAttackers = 2u;
constexpr u8 kAutoAoe = 1u;
constexpr u8 kAutoSupport = 1u;
constexpr u8 kAutoDefend = 1u;

constexpr u8 kTacticalAttackers = 2u;
constexpr u8 kTacticalAoe = 1u;
constexpr u8 kTacticalSupport = 2u;
constexpr u8 kTacticalDefend = 1u;

constexpr u8 kAggressiveAttackers = 3u;
constexpr u8 kAggressiveAoe = 2u;
constexpr u8 kAggressiveSupport = 1u;
constexpr u8 kAggressiveDefend = 0u;

struct RoundTicketBudgets {
    u32 attackers = 0u;
    u32 aoe = 0u;
    u32 support = 0u;
    u32 defend = 0u;
};

[[nodiscard]] bool IsCandidateEligible(const EnemyTicketCandidate& candidate) noexcept {
    return candidate.active && candidate.alive && !candidate.confused && !candidate.charging;
}

[[nodiscard]] EnemyActionRole AssignCandidateRole(const EnemyTicketCandidate& candidate, bool allow_examine,
                                                  RoundTicketBudgets& budgets, bool& any_offense_chosen) noexcept {
    switch (candidate.preferred_role) {
    case EnemyActionRole::Aoe:
        if (budgets.aoe > 0u) {
            --budgets.aoe;
            any_offense_chosen = true;
            return EnemyActionRole::Aoe;
        }
        if (budgets.attackers > 0u) {
            --budgets.attackers;
            any_offense_chosen = true;
            return EnemyActionRole::Attack;
        }
        if (allow_examine && candidate.can_examine) {
            return EnemyActionRole::Examine;
        }
        if (budgets.defend > 0u) {
            --budgets.defend;
        }
        return EnemyActionRole::Defend;

    case EnemyActionRole::Attack:
        if (budgets.attackers > 0u) {
            --budgets.attackers;
            any_offense_chosen = true;
            return EnemyActionRole::Attack;
        }
        if (candidate.can_support && budgets.support > 0u) {
            --budgets.support;
            return EnemyActionRole::Support;
        }
        if (allow_examine && candidate.can_examine) {
            return EnemyActionRole::Examine;
        }
        if (budgets.defend > 0u) {
            --budgets.defend;
        }
        return EnemyActionRole::Defend;

    case EnemyActionRole::Support:
        if (budgets.support > 0u) {
            --budgets.support;
            return EnemyActionRole::Support;
        }
        if (budgets.attackers > 0u) {
            --budgets.attackers;
            any_offense_chosen = true;
            return EnemyActionRole::Attack;
        }
        if (allow_examine && candidate.can_examine) {
            return EnemyActionRole::Examine;
        }
        if (budgets.defend > 0u) {
            --budgets.defend;
        }
        return EnemyActionRole::Defend;

    case EnemyActionRole::Examine:
        if (allow_examine) {
            return EnemyActionRole::Examine;
        }
        if (budgets.defend > 0u) {
            --budgets.defend;
            return EnemyActionRole::Defend;
        }
        if (budgets.attackers > 0u) {
            --budgets.attackers;
            any_offense_chosen = true;
            return EnemyActionRole::Attack;
        }
        return EnemyActionRole::Defend;

    case EnemyActionRole::Defend:
        if (budgets.defend > 0u) {
            --budgets.defend;
            return EnemyActionRole::Defend;
        }
        if (budgets.attackers > 0u) {
            --budgets.attackers;
            any_offense_chosen = true;
            return EnemyActionRole::Attack;
        }
        if (candidate.can_support && budgets.support > 0u) {
            --budgets.support;
            return EnemyActionRole::Support;
        }
        if (allow_examine && candidate.can_examine) {
            return EnemyActionRole::Examine;
        }
        return EnemyActionRole::Defend;

    case EnemyActionRole::Scripted:
        return EnemyActionRole::Scripted;
    }
    return EnemyActionRole::Defend;
}

[[nodiscard]] u32 PickAntiDogpileTarget(EnemyTicketState& state, Span<const u32> alive_ally_ids,
                                        u32 preferred_target) noexcept {
    const usize tracked = std::min(alive_ally_ids.size(), kMaxTicketTrackedAllies);
    if (tracked <= 1u) {
        return preferred_target;
    }

    u8 min_hits = std::numeric_limits<u8>::max();
    for (usize i = 0u; i < tracked; ++i) {
        min_hits = std::min(min_hits, state.ally_target_hits[i]);
    }

    usize chosen_idx = tracked;
    for (usize i = 0u; i < tracked; ++i) {
        if (state.ally_target_hits[i] != min_hits) {
            continue;
        }
        if (alive_ally_ids[i] == preferred_target) {
            chosen_idx = i;
            break;
        }
        if (chosen_idx == tracked) {
            chosen_idx = i;
        }
    }

    if (chosen_idx >= tracked) {
        return preferred_target;
    }

    if (state.ally_target_hits[chosen_idx] < std::numeric_limits<u8>::max()) {
        ++state.ally_target_hits[chosen_idx];
    }
    return alive_ally_ids[chosen_idx];
}

} // namespace

EnemyTicketConfig ResolveTicketPresetConfig(EnemyTicketPreset preset) noexcept {
    switch (preset) {
    case EnemyTicketPreset::Off:
        return EnemyTicketConfig{
            .preset = EnemyTicketPreset::Off,
            .attackers = kAutoAttackers,
            .aoe = kAutoAoe,
            .support = kAutoSupport,
            .defend = kAutoDefend,
            .anti_dogpile = true,
            .allow_examine = true,
        };
    case EnemyTicketPreset::Auto:
        return EnemyTicketConfig{
            .preset = EnemyTicketPreset::Auto,
            .attackers = kAutoAttackers,
            .aoe = kAutoAoe,
            .support = kAutoSupport,
            .defend = kAutoDefend,
            .anti_dogpile = true,
            .allow_examine = true,
        };
    case EnemyTicketPreset::Tactical:
        return EnemyTicketConfig{
            .preset = EnemyTicketPreset::Tactical,
            .attackers = kTacticalAttackers,
            .aoe = kTacticalAoe,
            .support = kTacticalSupport,
            .defend = kTacticalDefend,
            .anti_dogpile = true,
            .allow_examine = true,
        };
    case EnemyTicketPreset::Aggressive:
        return EnemyTicketConfig{
            .preset = EnemyTicketPreset::Aggressive,
            .attackers = kAggressiveAttackers,
            .aoe = kAggressiveAoe,
            .support = kAggressiveSupport,
            .defend = kAggressiveDefend,
            .anti_dogpile = true,
            .allow_examine = true,
        };
    case EnemyTicketPreset::Custom:
        return EnemyTicketConfig{
            .preset = EnemyTicketPreset::Custom,
            .attackers = kAutoAttackers,
            .aoe = kAutoAoe,
            .support = kAutoSupport,
            .defend = kAutoDefend,
            .anti_dogpile = true,
            .allow_examine = true,
        };
    }
    return EnemyTicketConfig{};
}

usize DecideEnemyRoundTickets(const EnemyTicketConfig& cfg, EnemyTicketState& state,
                              Span<const EnemyTicketCandidate> candidates, Span<const u32> alive_ally_ids,
                              MutSpan<EnemyTicketDecision> out) noexcept {
    if (cfg.preset == EnemyTicketPreset::Off) {
        const usize count = std::min(candidates.size(), out.size());
        for (usize i = 0u; i < count; ++i) {
            out[i] = EnemyTicketDecision{
                .actor_index = candidates[i].actor_index,
                .assigned_role = candidates[i].preferred_role,
                .assigned_target = candidates[i].preferred_target,
                .modified = false,
            };
        }
        return count;
    }

    const EnemyTicketConfig resolved =
        cfg.preset == EnemyTicketPreset::Custom ? cfg : ResolveTicketPresetConfig(cfg.preset);

    ++state.round_index;

    RoundTicketBudgets budgets{
        .attackers = static_cast<u32>(resolved.attackers),
        .aoe = static_cast<u32>(resolved.aoe),
        .support = static_cast<u32>(resolved.support),
        .defend = static_cast<u32>(resolved.defend),
    };

    if (state.offense_debt > 0) {
        ++budgets.attackers;
        --state.offense_debt;
    }

    usize written = 0u;
    usize eligible_non_scripted = 0u;
    bool any_offense_chosen = false;

    for (const EnemyTicketCandidate& candidate : candidates) {
        if (written >= out.size()) {
            break;
        }
        if (!IsCandidateEligible(candidate)) {
            continue;
        }

        if (candidate.scripted || candidate.preferred_role == EnemyActionRole::Scripted) {
            out[written++] = EnemyTicketDecision{
                .actor_index = candidate.actor_index,
                .assigned_role = candidate.preferred_role,
                .assigned_target = candidate.preferred_target,
                .modified = false,
            };
            continue;
        }

        ++eligible_non_scripted;

        const EnemyActionRole assigned_role =
            AssignCandidateRole(candidate, cfg.allow_examine, budgets, any_offense_chosen);
        u32 assigned_target = candidate.preferred_target;
        if (assigned_role == EnemyActionRole::Attack && cfg.anti_dogpile && alive_ally_ids.size() > 1u) {
            assigned_target = PickAntiDogpileTarget(state, alive_ally_ids, candidate.preferred_target);
        }

        const bool modified =
            (assigned_role != candidate.preferred_role) || (assigned_target != candidate.preferred_target);
        out[written++] = EnemyTicketDecision{
            .actor_index = candidate.actor_index,
            .assigned_role = assigned_role,
            .assigned_target = assigned_target,
            .modified = modified,
        };
    }

    if (eligible_non_scripted > 0u && !any_offense_chosen) {
        state.offense_debt = std::min(state.offense_debt + 1, kMaxOffenseDebt);
    }

    return written;
}

void SerializeTicketState(const EnemyTicketState& state, std::vector<byte>& out) {
    out.reserve(out.size() + kTicketStateWireBytes);
    ::core::AppendLe(out, kTicketStateMagic);
    ::core::AppendLe(out, kTicketStateVersion);
    ::core::AppendLe(out, static_cast<u16>(kMaxTicketTrackedAllies));
    ::core::AppendLe(out, state.round_index);
    ::core::AppendLe(out, static_cast<u32>(state.offense_debt));
    for (const u8 hits : state.ally_target_hits) {
        ::core::AppendLe(out, hits);
    }
}

bool DeserializeTicketState(ByteSpan data, EnemyTicketState& out) noexcept {
    ::core::ByteReader reader{data};
    const auto magic = reader.Le<u32>();
    const auto version = reader.Le<u16>();
    const auto tracked_count = reader.Le<u16>();
    const auto round_index = reader.Le<u32>();
    const auto raw_debt = reader.Le<u32>();

    if (!magic || !version || !tracked_count || !round_index || !raw_debt) {
        return false;
    }
    if (*magic != kTicketStateMagic || *version != kTicketStateVersion ||
        *tracked_count != static_cast<u16>(kMaxTicketTrackedAllies)) {
        return false;
    }

    EnemyTicketState parsed{};
    parsed.round_index = *round_index;
    parsed.offense_debt = static_cast<i32>(*raw_debt);
    for (u8& hits : parsed.ally_target_hits) {
        const auto value = reader.Le<u8>();
        if (!value) {
            return false;
        }
        hits = *value;
    }

    out = parsed;
    return true;
}

} // namespace bof3::battle
