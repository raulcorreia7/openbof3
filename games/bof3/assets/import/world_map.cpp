#include <bof3/assets/formats/addresses.hpp>
#include <engine/core/bytes.hpp>

#include "area_sprites.hpp"
#include "catalog.hpp"
#include "world_map_layout.hpp"

#include <algorithm>
#include <format>

namespace bof3::assets::import {
namespace {
using bof3::assets::formats::kUsaAddresses;

template <class T> T Read(ByteSpan bytes, usize at) {
    auto value = core::ReadLe<T>(bytes, at);
    if (!value) throw std::runtime_error("truncated regional overlay");
    return *value;
}

constexpr usize kAreasPerWorld = 38u;
constexpr usize kMaxWorldIndex = 4u;
constexpr usize kAreaDirOffset = 0xe9974u;
constexpr usize kAreaDirEntryBytes = 4u;
constexpr usize kPortalsHeaderOffset = 32u;
constexpr usize kPortalEntryBytes = 4u;
constexpr usize kGuideTableHeaderOffset = 68u;
constexpr usize kGuideRowBytes = 32u;
constexpr usize kFishingDummyAreaA = 121u;
constexpr usize kFishingDummyAreaB = 152u;
constexpr usize kFishingSpriteSlot = 3u;
constexpr usize kFishingSpotIndexOffset = 3u;

WorldMapContent::Region Region(const CatalogSource& disc, ByteSpan executable, RegionLayout layout) {
    const auto id = layout.area;
    const auto archive = ReadArchive(
        disc, std::format("bin/world{:02}/area{:03}.emi", std::min<usize>(kMaxWorldIndex, id / kAreasPerWorld), id));
    const auto module = Entry(archive, kUsaAddresses.modules[6]);
    const usize header = Read<u32>(executable, kAreaDirOffset + id * kAreaDirEntryBytes) - kUsaAddresses.modules[6];
    const usize portals = Read<u32>(module, header + kPortalsHeaderOffset) - kUsaAddresses.modules[6];
    const auto bytes = (layout.labels + layout.fishing) * kPortalEntryBytes;
    if (portals > module.size() || portals < bytes) throw std::runtime_error("invalid regional portal table");
    const AreaSprites sprites(archive);
    WorldMapContent::Region result{id, layout.title, sprites.Render(layout.actor, 1), {}};
    for (usize i = 0; i < layout.labels; ++i) {
        const auto row = portals - bytes + i * kPortalEntryBytes;
        const auto area = Read<u16>(module, row);
        const auto slot = Read<u16>(module, row + 2);
        auto& landmark = result.landmarks.emplace_back(area, sprites.Render(layout.actor, slot), std::vector<u32>{});
        for (usize j = 0; j < layout.guides; ++j) {
            const auto offset = header + kGuideTableHeaderOffset + j * kGuideRowBytes;
            if (Read<u16>(module, offset) != area) continue;
            // Each guide record has fifteen chapter-dependent message references.
            for (usize k = 2; k < kGuideRowBytes; k += 2) landmark.guide.push_back(Read<u16>(module, offset + k));
            break;
        }
    }
    // The sea and desert overlays have a dummy copy of the slot-zero row.
    for (usize i = 0; i < layout.fishing && id != kFishingDummyAreaA && id != kFishingDummyAreaB; ++i) {
        const auto row = portals - kPortalEntryBytes * (layout.fishing - i);
        const auto area = Read<u8>(module, row + 2);
        const usize spot = usize{Read<u8>(module, row + kFishingSpotIndexOffset)} + 1;
        const Vec2 position = Vec2{Read<u8>(module, row), Read<u8>(module, row + 1)} + Vec2{.5f};
        result.landmarks.push_back({area, sprites.Render(layout.actor, kFishingSpriteSlot), {}, spot, position});
    }
    return result;
}
} // namespace

void LoadWorldMap(const CatalogSource& disc, WorldMapContent& map) {
    const auto executable = disc.ReadFile("slus_004.22");
    if (!executable) throw std::runtime_error(executable.error());
    map.regions.clear();
    for (const auto& layout : kRegions) map.regions.push_back(Region(disc, *executable, layout));
}
} // namespace bof3::assets::import
