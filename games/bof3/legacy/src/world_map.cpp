#include <content/retail/addresses.hpp>
#include <foundation/base/bytes.hpp>

#include "area_sprites.hpp"

#include <algorithm>
#include <format>

namespace bof3::legacy {
namespace {
using content::retail::usa_addresses;

// US regional overlays store (destination, sprite slot) pairs before the portal
// segments. Fishing coordinates between those two tables vary by region.
// Land maps also have a location guide immediately after the field header.
struct RegionLayout {
    usize area, title;
    u16 actor;
    usize labels, fishing, guides;
};

constexpr RegionLayout regions[]{{16, 4, 15, 9, 3, 9},   {33, 4, 15, 6, 3, 6},    {45, 2, 59, 10, 3, 11},
                                 {65, 2, 83, 11, 2, 11}, {87, 0, 342, 10, 3, 10}, {88, 0, 343, 7, 3, 7},
                                 {115, 0, 455, 5, 2, 5}, {121, 0, 344, 4, 1, 0},  {104, 5, 344, 1, 0, 0},
                                 {151, 0, 465, 7, 1, 7}, {152, 0, 465, 3, 1, 3}};

template <class T> T read(ByteSpan bytes, usize at) {
    auto value = foundation::base::read_le<T>(bytes, at);
    if (!value) throw std::runtime_error("truncated regional overlay");
    return *value;
}

WorldMapContent::Region region(const DiscCueReader& disc, ByteSpan executable, RegionLayout layout) {
    const auto id = layout.area;
    const auto archive =
        read_archive(disc, std::format("bin/world{:02}/area{:03}.emi", std::min<usize>(4, id / 38), id));
    const auto module = entry(archive, usa_addresses.modules[6]);
    const usize header = read<u32>(executable, 0xe9974 + id * 4) - usa_addresses.modules[6];
    const usize portals = read<u32>(module, header + 32) - usa_addresses.modules[6];
    const auto bytes = (layout.labels + layout.fishing) * 4;
    if (portals > module.size() || portals < bytes) throw std::runtime_error("invalid regional portal table");
    const AreaSprites sprites(archive);
    WorldMapContent::Region result{id, layout.title, sprites.render(layout.actor, 1), {}};
    for (usize i = 0; i < layout.labels; ++i) {
        const auto row = portals - bytes + i * 4;
        const auto area = read<u16>(module, row);
        const auto slot = read<u16>(module, row + 2);
        auto& landmark = result.landmarks.emplace_back(area, sprites.render(layout.actor, slot), std::vector<u32>{});
        for (usize j = 0; j < layout.guides; ++j) {
            const auto offset = header + 68 + j * 32;
            if (read<u16>(module, offset) != area) continue;
            // Each guide record has fifteen chapter-dependent message references.
            for (usize k = 2; k < 32; k += 2) landmark.guide.push_back(read<u16>(module, offset + k));
            break;
        }
    }
    // The sea and desert overlays have a dummy copy of the slot-zero row.
    for (usize i = 0; i < layout.fishing && id != 121 && id != 152; ++i) {
        const auto row = portals - 4 * (layout.fishing - i);
        const auto area = read<u8>(module, row + 2);
        const usize spot = usize{read<u8>(module, row + 3)} + 1;
        const Vec2 position = Vec2{read<u8>(module, row), read<u8>(module, row + 1)} + Vec2{.5f};
        result.landmarks.push_back({area, sprites.render(layout.actor, 3), {}, spot, position});
    }
    return result;
}
} // namespace

void load_world_map(const DiscCueReader& disc, WorldMapContent& map) {
    const auto executable = disc.read_file("slus_004.22");
    if (!executable) throw std::runtime_error(executable.error());
    map.regions.clear();
    for (const auto& layout : regions) map.regions.push_back(region(disc, *executable, layout));
}
} // namespace bof3::legacy
