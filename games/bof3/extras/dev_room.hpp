#pragma once

// Diegetic walk-in multi-room Dev Room (central hub + 4 open-doorway boss/enemy wings).
// Strictly menu-only entry with blocking-area/cutscene refusal, zero random encounters,
// visible in-world characters/bosses/enemies, and in-place battle return without warping.

#include <bof3/assets/schema/content.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

namespace bof3::extras {

using ::core::f32;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::Vec2;
using ::core::Vec3;

inline constexpr u16 kDevRoomAreaId = 0xFF00u;
inline constexpr StrView kDevRoomAreaSlug = "dev_room";
inline constexpr u32 kDevRoomMapWidth = 48u;
inline constexpr u32 kDevRoomMapHeight = 40u;
inline constexpr Vec3 kDevRoomHubSpawn{24.0f, 0.0f, 20.0f};

[[nodiscard]] constexpr bool IsDevRoomArea(u16 area_id) noexcept {
    return area_id == kDevRoomAreaId;
}

enum class DevRoomEntryVerdict : u8 {
    Allowed = 0,
    BlockedNotInGameplay,
    BlockedActiveCutscene,
    BlockedStoryLockArea,
    BlockedAlreadyInside,
};

[[nodiscard]] StrView DevRoomVerdictReason(DevRoomEntryVerdict verdict) noexcept;

struct DevRoomReturnSnapshot {
    bool valid = false;
    u16 area_id = 0u;
    Str area_slug{"area024"};
    Vec3 position{0.0f, 0.0f, 0.0f};
    u8 facing = 0u;
};

enum class DevRoomChamber : u8 {
    CentralHub = 0,
    NorthAct1Bosses,
    EastMidGameBosses,
    WestEndgameBosses,
    SouthEnemyArena,
};

enum class DevRoomEntityRole : u8 {
    ReturnKeeper = 0,
    PartyKeeper,
    LevelMentor,
    GeneArchivist,
    ScalingHerald,
    HealShrine,
    BossFight,
    EnemyFight,
};

struct DevRoomEntitySpec {
    u32 placement_id = 0u;
    DevRoomChamber chamber = DevRoomChamber::CentralHub;
    DevRoomEntityRole role = DevRoomEntityRole::HealShrine;
    u16 encounter_id = 0u;
    Vec2 tile_pos{0.0f, 0.0f};
    StrView name{};
    StrView dialogue{};
    u32 primary_rgba = 0xFFFFFFFFu;
    u32 accent_rgba = 0xFF808080u;
};

[[nodiscard]] Span<const DevRoomEntitySpec> DevRoomEntities() noexcept;
[[nodiscard]] const DevRoomEntitySpec* FindDevRoomEntity(u32 placement_id) noexcept;
void BuildDevRoomFieldMap(FieldMap& out_map, const GameContent* content = nullptr);

} // namespace bof3::extras
