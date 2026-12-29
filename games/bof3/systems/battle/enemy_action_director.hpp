#pragma once

// Opt-in Enemy Action Tickets Director (namespace bof3::battle).
// Coordinates multi-enemy round budgets (attackers, AoE, support, defend),
// offense debt recovery, anti-dogpile target spreading, and scripted bypass.
// Preset::Off is a strict passthrough with zero state mutation.

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <vector>

namespace bof3::battle {

using ::core::byte;
using ::core::ByteSpan;
using ::core::i32;
using ::core::MutSpan;
using ::core::Span;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kMaxTicketTrackedAllies = 8u;

enum class EnemyTicketPreset : u8 {
    Off = 0,
    Auto = 1,
    Tactical = 2,
    Aggressive = 3,
    Custom = 4,
};

enum class EnemyActionRole : u8 {
    Attack = 0,
    Aoe = 1,
    Support = 2,
    Defend = 3,
    Examine = 4,
    Scripted = 5,
};

struct EnemyTicketConfig {
    EnemyTicketPreset preset = EnemyTicketPreset::Off;
    u8 attackers = 2u;
    u8 aoe = 1u;
    u8 support = 1u;
    u8 defend = 1u;
    bool anti_dogpile = true;
    bool allow_examine = true;

    [[nodiscard]] constexpr bool operator==(const EnemyTicketConfig&) const noexcept = default;
};

struct EnemyTicketCandidate {
    u32 actor_index = 0u;
    EnemyActionRole preferred_role = EnemyActionRole::Attack;
    u32 preferred_target = 0u;
    bool active = true;
    bool alive = true;
    bool confused = false;
    bool charging = false;
    bool scripted = false;
    bool can_aoe = false;
    bool can_support = false;
    bool can_examine = false;
};

struct EnemyTicketDecision {
    u32 actor_index = 0u;
    EnemyActionRole assigned_role = EnemyActionRole::Attack;
    u32 assigned_target = 0u;
    bool modified = false;

    [[nodiscard]] constexpr bool operator==(const EnemyTicketDecision&) const noexcept = default;
};

struct EnemyTicketState {
    u32 round_index = 0u;
    i32 offense_debt = 0;
    std::array<u8, kMaxTicketTrackedAllies> ally_target_hits{};

    [[nodiscard]] constexpr bool operator==(const EnemyTicketState&) const noexcept = default;
};

[[nodiscard]] EnemyTicketConfig ResolveTicketPresetConfig(EnemyTicketPreset preset) noexcept;

[[nodiscard]] usize DecideEnemyRoundTickets(const EnemyTicketConfig& cfg, EnemyTicketState& state,
                                            Span<const EnemyTicketCandidate> candidates, Span<const u32> alive_ally_ids,
                                            MutSpan<EnemyTicketDecision> out) noexcept;

void SerializeTicketState(const EnemyTicketState& state, std::vector<byte>& out);

[[nodiscard]] bool DeserializeTicketState(ByteSpan data, EnemyTicketState& out) noexcept;

} // namespace bof3::battle
