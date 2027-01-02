#include <bof3/assets/formats/addresses.hpp>
#include <engine/core/bytes.hpp>

#include "area_sprites.hpp"
#include "catalog.hpp"
#include "field_routes.hpp"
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
constexpr usize kGuideTableHeaderOffset = 68u;
constexpr usize kGuideRowBytes = 32u;
constexpr usize kFishingSpriteSlot = 3u;

WorldMapContent::Region Region(const CatalogSource& disc, ByteSpan executable, RegionLayout layout) {
    const auto id = layout.area;
    const auto archive = ReadArchive(
        disc, std::format("bin/world{:02}/area{:03}.emi", std::min<usize>(kMaxWorldIndex, id / kAreasPerWorld), id));
    const auto module = Entry(archive, kUsaAddresses.modules[6]);
    const usize header = Read<u32>(executable, kAreaDirOffset + id * kAreaDirEntryBytes) - kUsaAddresses.modules[6];
    if (header > module.size()) throw std::runtime_error("invalid regional header");
    const AreaSprites sprites(archive);
    WorldMapContent::Region result{id, layout.title, sprites.Render(layout.actor, 1), {}};
    for (const auto& point : RegionalPoints(module, module.subspan(header), id)) {
        const auto area = point.area;
        if (point.fishing_spot) {
            result.landmarks.push_back(
                {area, sprites.Render(layout.actor, kFishingSpriteSlot), {}, point.fishing_spot, point.position});
            continue;
        }
        const auto slot = point.slot;
        auto& landmark = result.landmarks.emplace_back(area, sprites.Render(layout.actor, slot), std::vector<u32>{});
        for (usize j = 0; j < layout.guides; ++j) {
            const auto offset = header + kGuideTableHeaderOffset + j * kGuideRowBytes;
            if (Read<u16>(module, offset) != area) continue;
            // Each guide record has fifteen chapter-dependent message references.
            for (usize k = 2; k < kGuideRowBytes; k += 2) landmark.guide.push_back(Read<u16>(module, offset + k));
            break;
        }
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
