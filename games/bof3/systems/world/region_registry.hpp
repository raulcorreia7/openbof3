#pragma once

// Registry of all 5 retail BOF3 world map folders (world00..world04) covering all 11
// regional FieldMap overlays loaded from disc (nodes, coastal ports, Outer Sea crossings,
// and desert regions).

#include <bof3/assets/schema/types.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <vector>

namespace bof3::world {

using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u8;
using ::core::usize;
using ::core::Vec2;
inline constexpr usize kWorldFolderCount = 5u; // world00..world04
inline constexpr usize kRegionalMapCount = 11u;
inline constexpr u16 kAreasPerWorldFolder = 38u;
inline constexpr u16 kWyndiaTeleporterAreaId = 100u;
inline constexpr u16 kDesertOfDeathAreaId = 189u;
inline constexpr u16 kDesertManmoAreaId = 196u;
inline constexpr u16 kManmoBossEncounterId = 49u;
inline constexpr u32 kManmoEnemyId = 0xA6u;

struct TeleporterPadSpec {
    u16 area_id = 0u;
    StrView display_name{};
    Vec2 spawn_xz{12.0f, 12.0f};
    u32 required_flag = 0u;
};

enum class WorldVehicle : u8 {
    Walk = 0,
    Ship = 1,
    BlackShip = 2,
    Air = 3,
};

struct RegionalWorldSpec {
    u16 area_id = 0u;
    u8 world_index = 0u;  // 0..4 -> world00..world04
    u8 region_index = 0u; // 0..10 -> WorldMapContent::regions index
    StrView slug{};
    StrView display_name{};
    bool is_sea_crossing = false;
    bool is_desert = false;
    bool allows_camp = true;
    WorldVehicle default_vehicle = WorldVehicle::Walk;
    Vec2 default_spawn{8.0f, 8.0f};
};

[[nodiscard]] Span<const RegionalWorldSpec> AllRegionalWorlds() noexcept;
[[nodiscard]] const RegionalWorldSpec* FindRegionalWorldByArea(u16 area_id) noexcept;
[[nodiscard]] const RegionalWorldSpec* FindRegionalWorldByIndex(u8 region_index) noexcept;
[[nodiscard]] std::vector<const RegionalWorldSpec*> RegionsInWorldFolder(u8 world_index);
[[nodiscard]] Str ResolveRegionalEmiPath(u16 area_id);
[[nodiscard]] bool IsWorldMapArea(u16 area_id) noexcept;
[[nodiscard]] Span<const TeleporterPadSpec> AllTeleporterPads() noexcept;
[[nodiscard]] const TeleporterPadSpec* FindTeleporterPadByArea(u16 area_id) noexcept;

} // namespace bof3::world
