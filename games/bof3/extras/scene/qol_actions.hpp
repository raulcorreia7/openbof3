#pragma once

// Non-original-game QoL party/inventory utilities and scaling stat adapters.

#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/party.hpp>
#include <bof3/systems/party/stats.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/sim/entity_store.hpp>

namespace bof3::extras {

// Deterministically sorts inventory stacks by StrID hash and unique items by display name.
void SortInventory(party::Inventory& inventory, const sim::EntityStore* reg = nullptr);

// Opt-in party-swap-anywhere checks & swap helper.
[[nodiscard]] bool CanSwapPartyMember(const sim::EntityStore& reg, const party::PartyRoster& roster,
                                      sim::Entity candidate, party::PartyChangeMode mode) noexcept;
bool SwapPartyMemberAnywhere(sim::EntityStore& reg, party::PartyRoster& roster, sim::Entity active_member,
                             sim::Entity candidate_member, party::PartyChangeMode mode,
                             party::PartySwapSpriteReload* out_reload = nullptr, const io::Vfs* vfs = nullptr);

// Computes average level across active party entities (clamped to [1, kMaxLevelUnlocked]).
[[nodiscard]] ::core::i32 ComputePartyAverageLevel(const sim::EntityStore& reg,
                                                   ::core::Span<const sim::Entity> party) noexcept;

// Scales resolved enemy attributes in-place using the active ScalingRuntimeState.
void ScaleEnemyAttributes(const ScalingRuntimeState& state, const Enemy& def, ::core::i32 party_avg_level, bool is_boss,
                          party::ResolvedAttributes& attrs) noexcept;

} // namespace bof3::extras
