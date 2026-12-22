#include "area_sprites.hpp"
#include "field_actors_internal.hpp"
#include "field_conditions.hpp"
#include "field_records.hpp"
#include "field_routes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace bof3::importer {
namespace {

using actors::big;
using actors::inside;
using actors::kAreaDirectoryOffset;
using actors::kFieldHeaderBytes;
using actors::kOverlayBase;
using actors::octet;
using actors::offset_of;
using actors::region;
using bof3::FieldMap;
using bof3::Placement;
using bof3::PlacementKind;

constexpr u16 kNoTalkRef = 0xFFFFu;
constexpr u32 kDirectSpriteFlag = 0x10000u;
constexpr u32 kActorStopOpcode = 0xFFu;
constexpr u32 kActorControlBase = 0xF0u;
constexpr u32 kFacingLeftMin = 5u;
constexpr usize kGarrDuelAreaIndex = 85u;

Vec2 actor_coordinate(ByteSpan row, usize at) noexcept {
    return Vec2{static_cast<f32>(octet(row, at)) + (octet(row, at - 1u) ? 0.5f : 0.0f),
                static_cast<f32>(octet(row, at + 2u)) + (octet(row, at + 1u) ? 0.5f : 0.0f)};
}

SpawnState walk_actors(ByteSpan module, ByteSpan header, const auto& visit) {
    SpawnState state;
    usize at = offset_of(header, 0u);
    if (!at) return state;
    for (;;) {
        const u32 op = octet(region(module, at, 1u), 0u);
        if (op == kActorStopOpcode) break;
        if (op < kActorControlBase) {
            const auto row = region(module, at, field::actor_records[op >> 4u].size);
            visit(at, row, state.guard);
            at += row.size();
        } else {
            const usize size = field::control_sizes[op - kActorControlBase];
            if (!size) throw std::runtime_error("invalid field condition");
            state.control(region(module, at, size));
            at += size;
        }
    }
    if (!state.branches.empty()) throw std::runtime_error("unterminated field condition");
    return state;
}

bool overlaps_warp(const FieldMap& area, Vec2 pos) noexcept {
    return std::ranges::any_of(area.placements, [&](const Placement& placement) {
        return placement.kind == PlacementKind::Warp &&
               std::abs(pos.x - placement.position.x) <= placement.half_extent.x + 0.5f &&
               std::abs(pos.y - placement.position.y) <= placement.half_extent.y + 0.5f;
    });
}

void decode_panel_actor(FieldMap& area, u32 family, usize offset, ByteSpan row, const FieldGuard& guard) {
    // Def-row actors reference area-defined 3D PanelPiece models rather than 2D AreaSprites entries.
    const Vec2 pos = actor_coordinate(row, 2u);
    if (!inside(area, pos) || pos == Vec2{}) return;
    const u16 talk_ref = big(row, 12u);
    Placement prop{};
    prop.position = pos;
    prop.id = static_cast<u32>(offset);
    prop.guard = guard;
    prop.value = octet(row, 9u);
    prop.direction = static_cast<u8>(octet(row, 0u) & 7u);
    prop.facing_left = prop.direction >= kFacingLeftMin;
    if (prop.value < area.models.size() && !area.models[prop.value].quads.empty()) prop.model_index = prop.value;
    const bool talks = talk_ref != kNoTalkRef;
    prop.talk_ref = talk_ref;
    if (family == 11u && !talks && !prop.model_index) return;
    prop.kind = talks ? PlacementKind::Actor : PlacementKind::Decoration;
    area.placements.push_back(std::move(prop));
}

void decode_prop_actor(FieldMap& area, usize offset, ByteSpan row, const FieldGuard& guard) {
    // Family 14 (Actor_Create) stages non-speaking scene props and effect anchors.
    const Vec2 pos = actor_coordinate(row, 3u);
    if (!inside(area, pos) || pos == Vec2{}) return;
    Placement prop{};
    prop.kind = PlacementKind::Decoration;
    prop.position = pos;
    prop.id = static_cast<u32>(offset);
    prop.guard = guard;
    prop.value = octet(row, 1u);
    prop.facing_left = (octet(row, 0u) & 7u) >= kFacingLeftMin;
    area.placements.push_back(std::move(prop));
}

void decode_direct_sprite_actor(FieldMap& area, usize offset, ByteSpan row, const FieldGuard& guard) {
    const u16 talk_ref = big(row, 12u);
    const Vec2 pos = actor_coordinate(row, 5u);
    if (talk_ref == kNoTalkRef || !inside(area, pos) || pos == Vec2{}) return;
    Placement npc{};
    npc.kind = PlacementKind::Actor;
    npc.position = pos;
    npc.id = static_cast<u32>(offset);
    npc.guard = guard;
    npc.sprite = kDirectSpriteFlag | octet(row, 1u);
    npc.facing_left = (octet(row, 0u) & 7u) >= kFacingLeftMin;
    npc.talk_ref = talk_ref;
    area.placements.push_back(std::move(npc));
}

void apply_actor_role(const FieldMap& area, u32 family, ByteSpan row, Placement& npc) noexcept {
    // Family 8 (Actor_SpawnBlocker) stamps solid walkmesh cells unless overlapping a doorway warp trigger.
    if (family == 8u && npc.kind == PlacementKind::Decoration && !overlaps_warp(area, npc.position)) {
        npc.blocks_walk = true;
    }
    if (family == 5u) {
        if (octet(row, 16u) == 0u) npc.kind = PlacementKind::Shop;
        if (octet(row, 16u) == 1u) npc.kind = PlacementKind::Inn;
        npc.value = octet(row, 17u);
    }
}

void apply_actor_sprites(u32 family, u16 id, ByteSpan row, const AreaSprites& sprites, Placement& npc) {
    const bool alternate = sprites.available(id, 1u);
    if (family == 9u) {
        actors::apply_reward(npc, octet(row, 8u), octet(row, 9u), octet(row, 10u), true);
        // GAME + 0x11e70 hides collected loose items and switches containers to pose 1.
        if (!(octet(row, 12u) & 1u) && alternate) npc.opened = sprites.render(id, 1u, true);
    }
    const auto pose = family != 9u && alternate ? 1u : 0u;
    if (sprites.available(id, pose)) npc.image = sprites.render(id, pose, true);
}

void decode_standard_actor(FieldMap& area, u32 family, ByteSpan module, usize offset, ByteSpan row,
                           const FieldGuard& guard, ByteSpan header, ByteSpan executable, const AreaSprites& sprites) {
    const usize x = field::actor_records[family].position + 1u;
    Placement npc{};
    npc.position = actor_coordinate(row, x);
    if (!inside(area, npc.position) || npc.position == Vec2{}) return;
    npc.id = static_cast<u32>(offset);
    npc.guard = guard;
    const auto id = big(row, 1u);
    npc.sprite = id;
    npc.facing_left = (octet(row, 0u) & 7u) >= kFacingLeftMin;
    const u16 talk_ref = family < 8u ? big(row, x + 7u) : kNoTalkRef;
    npc.talk_ref = talk_ref;
    npc.kind = talk_ref != kNoTalkRef ? PlacementKind::Actor : PlacementKind::Decoration;
    apply_actor_role(area, family, row, npc);
    apply_actor_sprites(family, id, row, sprites, npc);
    decode_route(npc, row, module, header, executable);
    if (!npc.waypoints.empty() && sprites.available(id, 1u)) npc.motion = sprites.animation(id, 1u);
    area.placements.push_back(std::move(npc));
}

void actor(FieldMap& area, ByteSpan module, usize offset, ByteSpan row, const FieldGuard& guard, ByteSpan header,
           ByteSpan executable, const AreaSprites& sprites) {
    const auto family = octet(module, offset) >> 4u;
    if (family == 12u || family == 13u || family > 14u) return;
    if (family == 10u || family == 11u) {
        decode_panel_actor(area, family, offset, row, guard);
    } else if (family == 14u) {
        decode_prop_actor(area, offset, row, guard);
    } else if (family == 6u) {
        decode_direct_sprite_actor(area, offset, row, guard);
    } else {
        decode_standard_actor(area, family, module, offset, row, guard, header, executable, sprites);
    }
}

usize header_offset(ByteSpan executable, usize index) {
    return offset_of(region(executable, kAreaDirectoryOffset + index * 4u, 4u), 0u);
}

ByteSpan field_header(ByteSpan module, ByteSpan executable, usize index) {
    return region(module, header_offset(executable, index), kFieldHeaderBytes);
}

} // namespace

std::array<Opt<u16>, 8> scripted_actors(const bof3::retail::EmiArchive& archive, ByteSpan executable, usize index) {
    std::array<Opt<u16>, 8> result{};
    const auto module = entry(archive, kOverlayBase);
    Opt<u32> duel_position;
    walk_actors(module, field_header(module, executable, index), [&](usize, ByteSpan row, const FieldGuard&) {
        const auto family = octet(row, 0u) >> 4u;
        // The Garr duel replaces the party sprite at the same coordinates with a local battle actor.
        if (index == kGarrDuelAreaIndex && family == 6u && octet(row, 1u) == 2u) {
            duel_position = core::load_le<u32>(row.data() + 4u);
        }
        if (family == 0u && duel_position && *duel_position == core::load_le<u32>(row.data() + 6u)) {
            result[0] = big(row, 1u);
        }
        if (family != 7u) return;
        const auto slot = octet(row, 16u);
        if (slot < result.size() && !result[slot]) result[slot] = big(row, 1u);
    });
    return result;
}

void decode_field_actors(const bof3::retail::EmiArchive& archive, ByteSpan executable, usize index,
                         const bof3::retail::WordGrid& stage_texture, Span<const u16> stage_palette, FieldMap& area) {
    const auto module = entry(archive, kOverlayBase);
    const usize hdr_off = header_offset(executable, index);
    const auto header = region(module, hdr_off, kFieldHeaderBytes);
    actors::decode_area_models(archive, module, header, hdr_off, stage_texture, stage_palette, area);
    actors::decode_portals(area, module, header);
    actors::decode_interactions(area, module, header);
    const AreaSprites sprites(archive);
    const auto state = walk_actors(module, header, [&](usize at, ByteSpan row, const FieldGuard& guard) {
        actor(area, module, at, row, guard, header, executable, sprites);
    });
    area.initial_chapter = state.chapter.value_or(1u);
    area.last_room = state.last_room;
}

void connect_field_entrances(std::vector<FieldMap>& areas) {
    std::vector<Opt<Vec2>> arrivals(areas.size());
    for (usize source = 0; source < areas.size(); ++source) {
        std::erase_if(areas[source].placements, [&](const Placement& p) {
            if (p.kind != PlacementKind::Warp || p.return_to_previous) return false;
            if (p.value >= areas.size() || !inside(areas[p.value], p.destination)) return true;
            if (p.value != source && !arrivals[p.value]) arrivals[p.value] = p.destination;
            return false;
        });
    }
    for (usize i = 0; i < areas.size(); ++i) {
        if (!arrivals[i]) continue;
        Placement entrance{};
        entrance.kind = PlacementKind::Entrance;
        entrance.position = *arrivals[i];
        areas[i].placements.push_back(std::move(entrance));
    }
}

} // namespace bof3::importer
