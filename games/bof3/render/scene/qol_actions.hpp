#pragma once

// Non-original-game QoL party/inventory utilities and scaling stat adapters.

#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/battle/battle_roster.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/party.hpp>
#include <bof3/systems/party/stats.hpp>
#include <engine/core/vfs/vfs.hpp>

namespace bof3::extras {

// Deterministically sorts inventory stacks and unique items by (category, display_name, item_id).
void SortInventory(party::Inventory& inventory, const GameContent* content);
void SortInventory(party::Inventory& inventory);

// Opt-in party-swap-anywhere checks & swap helper.
[[nodiscard]] bool CanSwapPartyMember(const party::PartyRoster& roster, CharacterId candidate,
                                      party::PartyChangeMode mode) noexcept;
bool SwapPartyMemberAnywhere(party::PartyRoster& roster, CharacterId active_member, CharacterId candidate_member,
                             party::PartyChangeMode mode, party::PartySwapSpriteReload* out_reload = nullptr,
                             const io::Vfs* vfs = nullptr);

// Computes average level across active party members (clamped to [1, kMaxLevelUnlocked]).
[[nodiscard]] ::core::i32 ComputePartyAverageLevel(const party::PartyRoster& roster) noexcept;
[[nodiscard]] ::core::i32 ComputePartyAverageLevel(const battle::BattleRoster& roster,
                                                   ::core::Span<const BattlerId> allies) noexcept;

// Scales resolved enemy attributes in-place using the active ScalingRuntimeState.
void ScaleEnemyAttributes(const ScalingRuntimeState& state, const Enemy& def, ::core::i32 party_avg_level, bool is_boss,
                          party::ComputedStats& attrs) noexcept;

} // namespace bof3::extras
