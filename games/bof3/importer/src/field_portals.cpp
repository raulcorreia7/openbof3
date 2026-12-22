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
void place_segment(Placement& placement, ByteSpan row, bool vertical, u32 length) noexcept {
    const auto half = static_cast<f32>(length) * 0.5f;
    placement.half_extent = vertical ? Vec2{0.5f, half} : Vec2{half, 0.5f};
    placement.position = Vec2{octet(row, 0u), octet(row, 1u)} + placement.half_extent;
}

// GAME + 0xa964 follows the first matching chapter flag in a destination table.
// The entry after the last condition is the unconditional fallback.
void warp_options(FieldMap& area, ByteSpan module, ByteSpan header, usize index, Placement& warp) {
    const auto table = offset_of(header, 36u);
    const auto counts = offset_of(header, 40u);
    const auto list = offset_of(region(module, table + index * 4u, 4u), 0u);
    const auto count = octet(region(module, counts + index, 1u), 0u);
    for (u32 i = 0; i <= count; ++i) {
        const auto row = region(module, list + i * 10u, 10u);
        warp.value = little(row, 0u);
        warp.destination = Vec2{little(row, 2u), little(row, 4u)} / 256.0f;
        if (i < count) warp.guard.clauses.push_back({{FieldStory::local_flag(octet(row, 6u), octet(row, 7u))}});
        area.placements.push_back(warp);
        if (i < count) warp.guard.clauses.back().negate = true;
    }
}

} // namespace

void apply_reward(Placement& spot, u32 flag, u32 id, u32 category, bool actor) noexcept {
    // GAME + 0x1d7f0 and + 0x1df88 use separate search and actor flag banks.
    spot.kind = PlacementKind::Chest;
    spot.id = flag == 255u ? 512u + spot.id : flag + (actor ? 256u : 0u);
    // Both currency branches multiply by five and shift by three.
    spot.value = category == kCurrencyCategory ? id * kZennyMultiplier : 1u;
    if (category != kCurrencyCategory) spot.item_proto_id = (u64{category + 1u} << 32u) | id;
}

void decode_portals(FieldMap& area, ByteSpan module, ByteSpan header) {
    const auto start = offset_of(header, 32u);
    if (!start) return;
    for (u32 i = 0; i <= octet(header, 48u); ++i) {
        const auto row = region(module, start + i * 12u, 12u);
        const auto target = little(row, 2u);
        if (!octet(row, 9u) || octet(row, 8u) > 1u) continue;
        Placement warp{};
        warp.kind = PlacementKind::Warp;
        warp.id = static_cast<u32>(start) + i * 12u;
        place_segment(warp, row, octet(row, 8u) != 0u, octet(row, 9u));
        if (!inside(area, warp.position)) continue;
        if (target == 0xFFFFu) {
            warp_options(area, module, header, little(row, 4u), warp);
            continue;
        }
        warp.value = target;
        warp.destination = Vec2{little(row, 4u), little(row, 6u)} / 256.0f;
        area.placements.push_back(std::move(warp));
    }
}

void decode_interactions(FieldMap& area, ByteSpan module, ByteSpan header) {
    const auto start = offset_of(header, 44u);
    if (!start) return;
    for (u32 i = 0; i <= octet(header, 49u); ++i) {
        const auto row = region(module, start + i * 8u, 8u);
        Placement spot{};
        spot.id = static_cast<u32>(start) + i * 8u;
        place_segment(spot, row, (octet(row, 2u) & 128u) != 0u, octet(row, 3u));
        if (!inside(area, spot.position)) continue;
        const auto id = octet(row, 5u);
        const auto category = octet(row, 6u);
        if (id < 128u) {
            apply_reward(spot, octet(row, 4u), id, category, false);
        } else {
            if (category != 1u && category != 2u) continue;
            spot.kind = PlacementKind::Actor;
            spot.talk_ref = static_cast<u16>((little(row, 4u) & 0x0FFFu) | (category == 2u ? 0x8000u : 0u));
        }
        area.placements.push_back(std::move(spot));
    }
}

} // namespace bof3::importer::actors
