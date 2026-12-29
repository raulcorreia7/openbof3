#include <bof3/systems/world/region_registry.hpp>

#include <algorithm>
#include <format>

namespace bof3::world {
namespace {

constexpr std::array<RegionalWorldSpec, kRegionalMapCount> kRegionalWorlds{{
    // world00 (area000..037): Yraall / Cedar Woods / McNeil / Momo's Tower
    {.area_id = 16u,
     .world_index = 0u,
     .region_index = 0u,
     .slug = "world00_yraall",
     .display_name = "Yraall Region",
     .is_sea_crossing = false,
     .is_desert = false,
     .allows_camp = true,
     .default_vehicle = WorldVehicle::Walk,
     .default_spawn = {12.0f, 12.0f}},
    {.area_id = 33u,
     .world_index = 0u,
     .region_index = 1u,
     .slug = "world00_wyndia_west",
     .display_name = "Western Wyndia",
     .is_sea_crossing = false,
     .is_desert = false,
     .allows_camp = true,
     .default_vehicle = WorldVehicle::Walk,
     .default_spawn = {14.0f, 14.0f}},
    // world01 (area038..075): Wyndia / Mt. Myrneg / Rhapala / Angel Tower
    {.area_id = 45u,
     .world_index = 1u,
     .region_index = 2u,
     .slug = "world01_wyndia",
     .display_name = "Wyndia Region",
     .is_sea_crossing = false,
     .is_desert = false,
     .allows_camp = true,
     .default_vehicle = WorldVehicle::Walk,
     .default_spawn = {16.0f, 12.0f}},
    {.area_id = 65u,
     .world_index = 1u,
     .region_index = 3u,
     .slug = "world01_rhapala",
     .display_name = "Rhapala Region",
     .is_sea_crossing = false,
     .is_desert = false,
     .allows_camp = true,
     .default_vehicle = WorldVehicle::Walk,
     .default_spawn = {16.0f, 16.0f}},
    // world02 (area076..113): Adult Dauna / Urkan / Black Ship Crossing
    {.area_id = 87u,
     .world_index = 2u,
     .region_index = 4u,
     .slug = "world02_dauna_adult",
     .display_name = "Dauna Region (Adult)",
     .is_sea_crossing = false,
     .is_desert = false,
     .allows_camp = true,
     .default_vehicle = WorldVehicle::Walk,
     .default_spawn = {12.0f, 12.0f}},
    {.area_id = 88u,
     .world_index = 2u,
     .region_index = 5u,
     .slug = "world02_urkan",
     .display_name = "Urkan Region",
     .is_sea_crossing = false,
     .is_desert = false,
     .allows_camp = true,
     .default_vehicle = WorldVehicle::Walk,
     .default_spawn = {14.0f, 14.0f}},
    {.area_id = 115u,
     .world_index = 3u,
     .region_index = 6u,
     .slug = "world03_maekyss",
     .display_name = "Maekyss Gorge Region",
     .is_sea_crossing = false,
     .is_desert = false,
     .allows_camp = true,
     .default_vehicle = WorldVehicle::Walk,
     .default_spawn = {14.0f, 14.0f}},
    {.area_id = 121u,
     .world_index = 3u,
     .region_index = 7u,
     .slug = "world03_outer_sea",
     .display_name = "Outer Sea",
     .is_sea_crossing = true,
     .is_desert = false,
     .allows_camp = false,
     .default_vehicle = WorldVehicle::Ship,
     .default_spawn = {12.0f, 12.0f}},
    {.area_id = 104u,
     .world_index = 2u,
     .region_index = 8u,
     .slug = "world02_black_ship",
     .display_name = "Outer Sea (Black Ship)",
     .is_sea_crossing = true,
     .is_desert = false,
     .allows_camp = false,
     .default_vehicle = WorldVehicle::BlackShip,
     .default_spawn = {12.0f, 12.0f}},
    {.area_id = 151u,
     .world_index = 3u,
     .region_index = 9u,
     .slug = "world03_kombinat",
     .display_name = "Kombinat & Dragnier",
     .is_sea_crossing = false,
     .is_desert = false,
     .allows_camp = true,
     .default_vehicle = WorldVehicle::Walk,
     .default_spawn = {14.0f, 14.0f}},
    // world04 (area152..199): Desert of Death / Caer Xhan / Myria Station
    {.area_id = 152u,
     .world_index = 4u,
     .region_index = 10u,
     .slug = "world04_desert",
     .display_name = "Desert of Death",
     .is_sea_crossing = false,
     .is_desert = true,
     .allows_camp = true,
     .default_vehicle = WorldVehicle::Walk,
     .default_spawn = {16.0f, 16.0f}},
}};

constexpr std::array<TeleporterPadSpec, 5u> kTeleporterPads{{
    {.area_id = kWyndiaTeleporterAreaId,
     .display_name = "Wyndia Basement",
     .spawn_xz = {70.0f, 52.0f},
     .required_flag = 0u},
    {.area_id = 36u, .display_name = "Checkpoint", .spawn_xz = {20.0f, 25.0f}, .required_flag = 0u},
    {.area_id = 59u, .display_name = "Plant / Mt. Myrneg", .spawn_xz = {18.0f, 20.0f}, .required_flag = 0u},
    {.area_id = 116u, .display_name = "Kombinat", .spawn_xz = {16.0f, 16.0f}, .required_flag = 0u},
    {.area_id = 165u, .display_name = "Caer Xhan", .spawn_xz = {20.0f, 20.0f}, .required_flag = 0u},
}};

} // namespace

Span<const RegionalWorldSpec> AllRegionalWorlds() noexcept {
    return kRegionalWorlds;
}

const RegionalWorldSpec* FindRegionalWorldByArea(u16 area_id) noexcept {
    if (area_id == kDesertOfDeathAreaId) {
        return &kRegionalWorlds[kRegionalMapCount - 1u];
    }
    for (const auto& spec : kRegionalWorlds) {
        if (spec.area_id == area_id) return &spec;
    }
    return nullptr;
}

Span<const TeleporterPadSpec> AllTeleporterPads() noexcept {
    return kTeleporterPads;
}

const TeleporterPadSpec* FindTeleporterPadByArea(u16 area_id) noexcept {
    for (const auto& pad : kTeleporterPads) {
        if (pad.area_id == area_id) return &pad;
    }
    return nullptr;
}

const RegionalWorldSpec* FindRegionalWorldByIndex(u8 region_index) noexcept {
    if (region_index >= kRegionalWorlds.size()) return nullptr;
    return &kRegionalWorlds[region_index];
}

std::vector<const RegionalWorldSpec*> RegionsInWorldFolder(u8 world_index) {
    std::vector<const RegionalWorldSpec*> out;
    for (const auto& spec : kRegionalWorlds) {
        if (spec.world_index == world_index) out.push_back(&spec);
    }
    return out;
}

Str ResolveRegionalEmiPath(u16 area_id) {
    const u32 world_idx = std::min<u32>(static_cast<u32>(kWorldFolderCount - 1u), area_id / kAreasPerWorldFolder);
    return std::format("bin/world{:02}/area{:03}.emi", world_idx, area_id);
}

bool IsWorldMapArea(u16 area_id) noexcept {
    return FindRegionalWorldByArea(area_id) != nullptr;
}

} // namespace bof3::world
