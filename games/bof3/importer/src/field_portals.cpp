#include "field_actors_internal.hpp"
#include "field_conditions.hpp"

#include <utility>

namespace bof3::importer::actors {
namespace {

using bof3::FieldMap;
using bof3::Placement;
using bof3::PlacementKind;

constexpr u32 kZennyMultiplier = 40u;
constexpr u32 kCurrencyCategory = 255u;

// Both tables store an inclusive last index and an axis-aligned run of trigger tiles.
void PlaceSegment(Placement& placement, ByteSpan row, bool vertical, u32 length) noexcept {
    const auto half = static_cast<f32>(length) * 0.5f;
    placement.half_extent = vertical ? Vec2{0.5f, half} : Vec2{half, 0.5f};
    placement.position = Vec2{Octet(row, 0u), Octet(row, 1u)} + placement.half_extent;
}

// GAME + 0xa964 follows the first matching chapter flag in a destination table.
// The entry after the last condition is the unconditional fallback.
void WarpOptions(FieldMap& area, ByteSpan module, ByteSpan header, usize index, Placement& warp) {
    const auto table = OffsetOf(header, 36u);
    const auto counts = OffsetOf(header, 40u);
    const auto list = OffsetOf(Region(module, table + index * 4u, 4u), 0u);
    const auto count = Octet(Region(module, counts + index, 1u), 0u);
    for (u32 i = 0; i <= count; ++i) {
        const auto row = Region(module, list + i * 10u, 10u);
        warp.value = Little(row, 0u);
        warp.destination = Vec2{Little(row, 2u), Little(row, 4u)} / 256.0f;
        if (i < count) warp.guard.clauses.push_back({{FieldStory::LocalFlag(Octet(row, 6u), Octet(row, 7u))}});
        area.placements.push_back(warp);
        if (i < count) warp.guard.clauses.back().negate = true;
    }
}

} // namespace

void ApplyReward(Placement& spot, u32 flag, u32 id, u32 category, bool actor) noexcept {
    // GAME + 0x1d7f0 and + 0x1df88 use separate search and actor flag banks.
    spot.kind = PlacementKind::Chest;
    spot.id = flag == 255u ? 512u + spot.id : flag + (actor ? 256u : 0u);
    // Both currency branches multiply by five and shift by three.
    spot.value = category == kCurrencyCategory ? id * kZennyMultiplier : 1u;
    if (category != kCurrencyCategory) spot.item_proto_id = (u64{category + 1u} << 32u) | id;
}

void DecodePortals(FieldMap& area, ByteSpan module, ByteSpan header) {
    const auto start = OffsetOf(header, 32u);
    if (!start) return;
    for (u32 i = 0; i <= Octet(header, 48u); ++i) {
        const auto row = Region(module, start + i * 12u, 12u);
        const auto target = Little(row, 2u);
        if (!Octet(row, 9u) || Octet(row, 8u) > 1u) continue;
        Placement warp{};
        warp.kind = PlacementKind::Warp;
        warp.id = static_cast<u32>(start) + i * 12u;
        PlaceSegment(warp, row, Octet(row, 8u) != 0u, Octet(row, 9u));
        if (!Inside(area, warp.position)) continue;
        if (target == 0xFFFFu) {
            WarpOptions(area, module, header, Little(row, 4u), warp);
            continue;
        }
        warp.value = target;
        warp.destination = Vec2{Little(row, 4u), Little(row, 6u)} / 256.0f;
        area.placements.push_back(std::move(warp));
    }
}

void DecodeInteractions(FieldMap& area, ByteSpan module, ByteSpan header) {
    const auto start = OffsetOf(header, 44u);
    if (!start) return;
    for (u32 i = 0; i <= Octet(header, 49u); ++i) {
        const auto row = Region(module, start + i * 8u, 8u);
        Placement spot{};
        spot.id = static_cast<u32>(start) + i * 8u;
        PlaceSegment(spot, row, (Octet(row, 2u) & 128u) != 0u, Octet(row, 3u));
        if (!Inside(area, spot.position)) continue;
        const auto id = Octet(row, 5u);
        const auto category = Octet(row, 6u);
        if (id < 128u) {
            ApplyReward(spot, Octet(row, 4u), id, category, false);
        } else {
            if (category != 1u && category != 2u) continue;
            spot.kind = PlacementKind::Actor;
            spot.talk_ref = static_cast<u16>((Little(row, 4u) & 0x0FFFu) | (category == 2u ? 0x8000u : 0u));
        }
        area.placements.push_back(std::move(spot));
    }
}

} // namespace bof3::importer::actors
