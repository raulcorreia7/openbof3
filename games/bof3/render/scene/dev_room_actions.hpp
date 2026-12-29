#pragma once

// Dev Room entity interaction actions (hero recruitment, Lv 1..1000 mentoring, gene unlock,
// scaling tier cycling, full party heal, and boss/enemy encounter building) decoupled from SceneHost.

#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <vector>

namespace core {
class AchievementRegistry;
} // namespace core

namespace bof3 {
struct Enemy;
} // namespace bof3

namespace bof3::core {
class CatalogView;
class Flags;
using FlagBank = Flags;
} // namespace bof3::core

namespace bof3::party {
struct Inventory;
struct PartyRoster;
} // namespace bof3::party

namespace bof3::story {
template <class T> class ProgramRegistry;
} // namespace bof3::story

namespace bof3::story::boss {
struct BossEncounter;
} // namespace bof3::story::boss

namespace bof3::extras {

enum class DevRoomChamber : ::core::u8;
enum class LabLampBank : ::core::u8;
struct DevRoomEntitySpec;
struct EnhancedSettings;
struct ScalingRuntimeState;

struct DevRoomActionContext {
    party::PartyRoster* roster = nullptr;
    party::Inventory* inventory = nullptr;
    bof3::core::FlagBank* flags = nullptr;
    const bof3::core::CatalogView* catalog = nullptr;
    const story::ProgramRegistry<story::boss::BossEncounter>* bosses = nullptr;
    EnhancedSettings* enhanced = nullptr;
    ScalingRuntimeState* scaling = nullptr;
    ::core::AchievementRegistry* achievements = nullptr;
    ::core::u64 tick_count = 0u;
    ::core::u8* level_tier = nullptr;
    ::core::u8* scaling_tier = nullptr;
};

void RecruitAllDevRoomHeroes(DevRoomActionContext& ctx);
void HealPartyFull(party::PartyRoster& roster) noexcept;
void ApplyDevRoomPartyLevel(party::PartyRoster& roster, ::core::i64 target_level);
[[nodiscard]] ::core::i64 AdvanceDevRoomLevelTier(DevRoomActionContext& ctx);
[[nodiscard]] ::core::StrView AdvanceDevRoomScalingTier(DevRoomActionContext& ctx,
                                                        ::core::i32& out_dragon_tier) noexcept;
void UnlockAllDevRoomDragonGenes(bof3::core::FlagBank& flags) noexcept;
[[nodiscard]] std::vector<Enemy>
BuildDevRoomEncounterFoes(const story::ProgramRegistry<story::boss::BossEncounter>& bosses,
                          const DevRoomEntitySpec& spec);
[[nodiscard]] ::core::Vec3 DevRoomChamberSpawn(DevRoomChamber chamber) noexcept;
[[nodiscard]] LabLampBank ActiveDevRoomLampBank() noexcept;
[[nodiscard]] LabLampBank CycleActiveDevRoomLampBank() noexcept;

} // namespace bof3::extras
