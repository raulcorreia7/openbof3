#pragma once

// Dev Room entity interaction actions (hero recruitment, Lv 1..1000 mentoring, gene unlock,
// scaling tier cycling, full party heal, and boss/enemy encounter building) decoupled from ShellHost.

#include <bof3/extras/dev_room.hpp>
#include <bof3/extras/enhanced_settings.hpp>
#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/story/data/boss_program.hpp>
#include <bof3/story/data/program_registry.hpp>
#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/flag_bank.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/party.hpp>
#include <engine/core/achievements.hpp>
#include <engine/sim/entity_store.hpp>

#include <vector>

namespace bof3::extras {

struct DevRoomActionContext {
    sim::EntityStore* registry = nullptr;
    party::PartyRoster* roster = nullptr;
    party::Inventory* inventory = nullptr;
    bof3::core::FlagBank* flags = nullptr;
    const bof3::core::CatalogView* catalog = nullptr;
    const story::ProgramRegistry<story::boss::BossOverlayProgram>* bosses = nullptr;
    EnhancedSettings* enhanced = nullptr;
    ScalingRuntimeState* scaling = nullptr;
    ::core::AchievementRegistry* achievements = nullptr;
    ::core::u64 tick_count = 0u;
    ::core::u8* level_tier = nullptr;
    ::core::u8* scaling_tier = nullptr;
};

void RecruitAllDevRoomHeroes(DevRoomActionContext& ctx);
void HealPartyFull(sim::EntityStore& reg, const party::PartyRoster& roster) noexcept;
void ApplyDevRoomPartyLevel(sim::EntityStore& reg, const party::PartyRoster& roster, ::core::i64 target_level);
[[nodiscard]] ::core::i64 AdvanceDevRoomLevelTier(DevRoomActionContext& ctx);
[[nodiscard]] ::core::StrView AdvanceDevRoomScalingTier(DevRoomActionContext& ctx,
                                                        ::core::i32& out_dragon_tier) noexcept;
void UnlockAllDevRoomDragonGenes(bof3::core::FlagBank& flags) noexcept;
[[nodiscard]] std::vector<Enemy>
BuildDevRoomEncounterFoes(const story::ProgramRegistry<story::boss::BossOverlayProgram>& bosses,
                          const DevRoomEntitySpec& spec);

} // namespace bof3::extras
