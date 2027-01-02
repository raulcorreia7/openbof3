#include "field_actors_internal.hpp"
#include "field_conditions.hpp"
#include "field_routes.hpp"
#include "world_map_layout.hpp"

#include <algorithm>
#include <utility>

namespace bof3::assets::import::actors {
namespace {

using bof3::FieldMap;
using bof3::Placement;
using bof3::PlacementKind;

constexpr u32 kZennyMultiplier = 40u;
constexpr u32 kCurrencyCategory = 255u;
constexpr u32 kUnflaggedRewardBase = 512u;
constexpr u32 kActorFlagBankBase = 256u;
constexpr u32 kCategoryIdShift = 32u;
constexpr usize kWarpOptionsHeaderOffset = 36u;
constexpr usize kWarpOptionCountsHeaderOffset = 40u;
constexpr usize kWarpOptionPtrBytes = 4u;
constexpr usize kWarpOptionRowBytes = 10u;
constexpr usize kWarpOptionDestXOffset = 2u;
constexpr usize kWarpOptionDestYOffset = 4u;
constexpr usize kWarpOptionBankOffset = 6u;
constexpr usize kWarpOptionFlagOffset = 7u;
constexpr f32 kDestCoordScale = 256.0f;
constexpr usize kPortalHeaderOffset = 32u;
constexpr usize kPortalCountHeaderOffset = 48u;
constexpr usize kPortalRowBytes = 12u;
constexpr usize kPortalDestXOffset = 4u;
constexpr usize kPortalDestYOffset = 6u;
constexpr usize kPortalAxisOffset = 8u;
constexpr usize kWarpFacingOffset = 8u;
constexpr usize kPortalFacingOffset = 10u;
constexpr usize kPortalLengthOffset = 9u;
constexpr u32 kConditionalWarpTarget = 0xFFFFu;
constexpr usize kInteractionHeaderOffset = 44u;
constexpr usize kInteractionCountHeaderOffset = 49u;
constexpr usize kInteractionRowBytes = 8u;
constexpr u32 kInteractionVerticalFlag = 128u;
constexpr usize kInteractionLengthOffset = 3u;
constexpr usize kInteractionFlagOffset = 4u;
constexpr usize kInteractionIdOffset = 5u;
constexpr usize kInteractionCategoryOffset = 6u;
constexpr u32 kInteractionRewardIdLimit = 128u;
constexpr u16 kTalkRefMask = 0x0FFFu;
constexpr u16 kTalkCategory2Bit = 0x8000u;

// Both tables store an inclusive last index and an axis-aligned run of trigger tiles.
void PlaceSegment(Placement& placement, ByteSpan row, bool vertical, u32 length) noexcept {
    const auto half = static_cast<f32>(length) * 0.5f;
    placement.half_extent = vertical ? Vec2{0.5f, half} : Vec2{half, 0.5f};
    placement.position = Vec2{Octet(row, 0u), Octet(row, 1u)} + placement.half_extent;
}

// GAME + 0xa964 follows the first matching chapter flag in a destination table.
// The entry after the last condition is the unconditional fallback.
void WarpOptions(FieldMap& area, ByteSpan module, ByteSpan header, usize index, Placement& warp) {
    const auto table = OffsetOf(header, kWarpOptionsHeaderOffset);
    const auto counts = OffsetOf(header, kWarpOptionCountsHeaderOffset);
    const auto list = OffsetOf(Region(module, table + index * kWarpOptionPtrBytes, kWarpOptionPtrBytes), 0u);
    const auto count = Octet(Region(module, counts + index, 1u), 0u);
    for (u32 i = 0; i <= count; ++i) {
        const auto row = Region(module, list + i * kWarpOptionRowBytes, kWarpOptionRowBytes);
        warp.direction = static_cast<u8>(Octet(row, kWarpFacingOffset));
        warp.value = Little(row, 0u);
        warp.destination =
            Vec2{Little(row, kWarpOptionDestXOffset), Little(row, kWarpOptionDestYOffset)} / kDestCoordScale;
        if (i < count) {
            warp.guard.clauses.push_back(
                {{FieldStory::LocalFlag(Octet(row, kWarpOptionBankOffset), Octet(row, kWarpOptionFlagOffset))}});
        }
        area.placements.push_back(warp);
        if (i < count) warp.guard.clauses.back().negate = true;
    }
}

} // namespace

void ApplyReward(Placement& spot, u32 flag, u32 id, u32 category, bool actor) noexcept {
    // GAME + 0x1d7f0 and + 0x1df88 use separate search and actor flag banks.
    spot.kind = PlacementKind::Chest;
    spot.id = flag == kCurrencyCategory ? kUnflaggedRewardBase + spot.id : flag + (actor ? kActorFlagBankBase : 0u);
    // Both currency branches multiply by five and shift by three.
    spot.value = category == kCurrencyCategory ? id * kZennyMultiplier : 1u;
    if (category != kCurrencyCategory) spot.item_proto_id = (u64{category + 1u} << kCategoryIdShift) | id;
}

void DecodePortals(FieldMap& area, ByteSpan module, ByteSpan header) {
    const auto start = OffsetOf(header, kPortalHeaderOffset);
    if (!start) return;
    for (u32 i = 0; i <= Octet(header, kPortalCountHeaderOffset); ++i) {
        const auto row = Region(module, start + i * kPortalRowBytes, kPortalRowBytes);
        const auto target = Little(row, 2u);
        if (!Octet(row, kPortalLengthOffset) || Octet(row, kPortalAxisOffset) > 1u) continue;
        Placement warp{};
        warp.kind = PlacementKind::Warp;
        warp.id = static_cast<u32>(start) + i * static_cast<u32>(kPortalRowBytes);
        PlaceSegment(warp, row, Octet(row, kPortalAxisOffset) != 0u, Octet(row, kPortalLengthOffset));
        if (!Inside(area, warp.position)) continue;
        if (target == kConditionalWarpTarget) {
            WarpOptions(area, module, header, Little(row, kPortalDestXOffset), warp);
            continue;
        }
        warp.direction = static_cast<u8>(Octet(row, kPortalFacingOffset));
        warp.value = target;
        warp.destination = Vec2{Little(row, kPortalDestXOffset), Little(row, kPortalDestYOffset)} / kDestCoordScale;
        area.placements.push_back(std::move(warp));
    }
}

void DecodeInteractions(FieldMap& area, ByteSpan module, ByteSpan header) {
    const auto start = OffsetOf(header, kInteractionHeaderOffset);
    if (!start) return;
    for (u32 i = 0; i <= Octet(header, kInteractionCountHeaderOffset); ++i) {
        const auto row = Region(module, start + i * kInteractionRowBytes, kInteractionRowBytes);
        Placement spot{};
        spot.id = static_cast<u32>(start) + i * static_cast<u32>(kInteractionRowBytes);
        PlaceSegment(spot, row, (Octet(row, 2u) & kInteractionVerticalFlag) != 0u,
                     Octet(row, kInteractionLengthOffset));
        if (!Inside(area, spot.position)) continue;
        const auto id = Octet(row, kInteractionIdOffset);
        const auto category = Octet(row, kInteractionCategoryOffset);
        if (id < kInteractionRewardIdLimit) {
            ApplyReward(spot, Octet(row, kInteractionFlagOffset), id, category, false);
        } else {
            if (category != 1u && category != 2u) continue;
            spot.kind = PlacementKind::Actor;
            spot.talk_ref = static_cast<u16>((Little(row, kInteractionFlagOffset) & kTalkRefMask) |
                                             (category == 2u ? kTalkCategory2Bit : 0u));
        }
        area.placements.push_back(std::move(spot));
    }
}

} // namespace bof3::assets::import::actors

namespace bof3::assets::import {
std::vector<RegionalPoint> RegionalPoints(ByteSpan module, ByteSpan header, usize area) {
    const RegionLayout* layout = std::ranges::find(kRegions, area, &RegionLayout::area);
    if (layout == std::end(kRegions)) return {};
    constexpr usize kRowSize = 4u;
    constexpr usize kSea = 121u;
    constexpr usize kDesert = 152u;
    constexpr usize kSpotIndex = 3u;
    const auto start =
        actors::OffsetOf(actors::Region(header, 0, actors::kFieldHeaderBytes), actors::kPortalHeaderOffset);
    const auto count = layout->labels + layout->fishing;
    if (start < count * kRowSize || start > module.size()) throw std::runtime_error("invalid regional portal table");
    std::vector<RegionalPoint> points;
    for (usize i = 0; i < count; ++i) {
        const auto row = actors::Region(module, start - (count - i) * kRowSize, kRowSize);
        if (i < layout->labels)
            points.push_back({actors::Little(row, 0), actors::Little(row, 2)});
        else if (area != kSea && area != kDesert)
            points.push_back({static_cast<u16>(actors::Octet(row, 2)), 0, actors::Octet(row, kSpotIndex) + 1u,
                              Vec2{actors::Octet(row, 0), actors::Octet(row, 1)} + Vec2{.5f}});
    }
    return points;
}

FieldTravel DecodeTravel(const formats::EmiArchive& archive, ByteSpan executable, usize index,
                         const FieldMap& terrain) {
    if (executable.empty()) return {};
    const auto module = formats::FindEntry(archive, actors::kOverlayBase, 0u);
    if (module.empty()) return {};
    const auto header = actors::Region(module, actors::HeaderOffset(executable, index), actors::kFieldHeaderBytes);
    FieldMap travel{};
    travel.width = terrain.width;
    travel.height = terrain.height;
    actors::DecodePortals(travel, module, header);
    actors::DecodeInteractions(travel, module, header);
    return {std::move(travel.placements), RegionalPoints(module, header, index)};
}
} // namespace bof3::assets::import
