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

using actors::Big;
using actors::Inside;
using actors::kAreaDirectoryOffset;
using actors::kFieldHeaderBytes;
using actors::kOverlayBase;
using actors::Octet;
using actors::OffsetOf;
using actors::Region;
using bof3::FieldMap;
using bof3::Placement;
using bof3::PlacementKind;

constexpr u16 kNoTalkRef = 0xFFFFu;
constexpr u32 kDirectSpriteFlag = 0x10000u;
constexpr u32 kActorStopOpcode = 0xFFu;
constexpr u32 kActorControlBase = 0xF0u;
constexpr u32 kFacingLeftMin = 5u;
constexpr usize kGarrDuelAreaIndex = 85u;

Vec2 ActorCoordinate(ByteSpan row, usize at) noexcept {
    return Vec2{static_cast<f32>(Octet(row, at)) + (Octet(row, at - 1u) ? 0.5f : 0.0f),
                static_cast<f32>(Octet(row, at + 2u)) + (Octet(row, at + 1u) ? 0.5f : 0.0f)};
}

SpawnState WalkActors(ByteSpan module, ByteSpan header, const auto& visit) {
    SpawnState state;
    usize at = OffsetOf(header, 0u);
    if (!at) return state;
    for (;;) {
        const u32 op = Octet(Region(module, at, 1u), 0u);
        if (op == kActorStopOpcode) break;
        if (op < kActorControlBase) {
            const auto row = Region(module, at, field::kActorRecords[op >> 4u].size);
            visit(at, row, state.guard);
            at += row.size();
        } else {
            const usize size = field::kControlSizes[op - kActorControlBase];
            if (!size) throw std::runtime_error("invalid field condition");
            state.Control(Region(module, at, size));
            at += size;
        }
    }
    if (!state.branches.empty()) throw std::runtime_error("unterminated field condition");
    return state;
}

bool OverlapsWarp(const FieldMap& area, Vec2 pos) noexcept {
    return std::ranges::any_of(area.placements, [&](const Placement& placement) {
        return placement.kind == PlacementKind::Warp &&
               std::abs(pos.x - placement.position.x) <= placement.half_extent.x + 0.5f &&
               std::abs(pos.y - placement.position.y) <= placement.half_extent.y + 0.5f;
    });
}

void DecodePanelActor(FieldMap& area, u32 family, usize offset, ByteSpan row, const FieldGuard& guard) {
    // Def-row actors reference area-defined 3D PanelPiece models rather than 2D AreaSprites entries.
    const Vec2 pos = ActorCoordinate(row, 2u);
    if (!Inside(area, pos) || pos == Vec2{}) return;
    const u16 talk_ref = Big(row, 12u);
    Placement prop{};
    prop.position = pos;
    prop.id = static_cast<u32>(offset);
    prop.guard = guard;
    prop.value = Octet(row, 9u);
    prop.direction = static_cast<u8>(Octet(row, 0u) & 7u);
    prop.facing_left = prop.direction >= kFacingLeftMin;
    if (prop.value < area.models.size() && !area.models[prop.value].quads.empty()) prop.model_index = prop.value;
    const bool talks = talk_ref != kNoTalkRef;
    prop.talk_ref = talk_ref;
    if (family == 11u && !talks && !prop.model_index) return;
    prop.kind = talks ? PlacementKind::Actor : PlacementKind::Decoration;
    area.placements.push_back(std::move(prop));
}

void DecodePropActor(FieldMap& area, usize offset, ByteSpan row, const FieldGuard& guard) {
    // Family 14 (Actor_Create) stages non-speaking scene props and effect anchors.
    const Vec2 pos = ActorCoordinate(row, 3u);
    if (!Inside(area, pos) || pos == Vec2{}) return;
    Placement prop{};
    prop.kind = PlacementKind::Decoration;
    prop.position = pos;
    prop.id = static_cast<u32>(offset);
    prop.guard = guard;
    prop.value = Octet(row, 1u);
    prop.facing_left = (Octet(row, 0u) & 7u) >= kFacingLeftMin;
    area.placements.push_back(std::move(prop));
}

void DecodeDirectSpriteActor(FieldMap& area, usize offset, ByteSpan row, const FieldGuard& guard) {
    const u16 talk_ref = Big(row, 12u);
    const Vec2 pos = ActorCoordinate(row, 5u);
    if (talk_ref == kNoTalkRef || !Inside(area, pos) || pos == Vec2{}) return;
    Placement npc{};
    npc.kind = PlacementKind::Actor;
    npc.position = pos;
    npc.id = static_cast<u32>(offset);
    npc.guard = guard;
    npc.sprite = kDirectSpriteFlag | Octet(row, 1u);
    npc.facing_left = (Octet(row, 0u) & 7u) >= kFacingLeftMin;
    npc.talk_ref = talk_ref;
    area.placements.push_back(std::move(npc));
}

void ApplyActorRole(const FieldMap& area, u32 family, ByteSpan row, Placement& npc) noexcept {
    // Family 8 (Actor_SpawnBlocker) stamps solid walkmesh cells unless overlapping a doorway warp trigger.
    if (family == 8u && npc.kind == PlacementKind::Decoration && !OverlapsWarp(area, npc.position)) {
        npc.blocks_walk = true;
    }
    if (family == 5u) {
        if (Octet(row, 16u) == 0u) npc.kind = PlacementKind::Shop;
        if (Octet(row, 16u) == 1u) npc.kind = PlacementKind::Inn;
        npc.value = Octet(row, 17u);
    }
}

void ApplyActorSprites(u32 family, u16 id, ByteSpan row, const AreaSprites& sprites, Placement& npc) {
    const bool alternate = sprites.Available(id, 1u);
    if (family == 9u) {
        actors::ApplyReward(npc, Octet(row, 8u), Octet(row, 9u), Octet(row, 10u), true);
        // GAME + 0x11e70 hides collected loose items and switches containers to pose 1.
        if (!(Octet(row, 12u) & 1u) && alternate) npc.opened = sprites.Render(id, 1u, true);
    }
    const auto pose = family != 9u && alternate ? 1u : 0u;
    if (sprites.Available(id, pose)) npc.image = sprites.Render(id, pose, true);
}

void DecodeStandardActor(FieldMap& area, u32 family, ByteSpan module, usize offset, ByteSpan row,
                         const FieldGuard& guard, ByteSpan header, ByteSpan executable, const AreaSprites& sprites) {
    const usize x = field::kActorRecords[family].position + 1u;
    Placement npc{};
    npc.position = ActorCoordinate(row, x);
    if (!Inside(area, npc.position) || npc.position == Vec2{}) return;
    npc.id = static_cast<u32>(offset);
    npc.guard = guard;
    const auto id = Big(row, 1u);
    npc.sprite = id;
    npc.facing_left = (Octet(row, 0u) & 7u) >= kFacingLeftMin;
    const u16 talk_ref = family < 8u ? Big(row, x + 7u) : kNoTalkRef;
    npc.talk_ref = talk_ref;
    npc.kind = talk_ref != kNoTalkRef ? PlacementKind::Actor : PlacementKind::Decoration;
    ApplyActorRole(area, family, row, npc);
    ApplyActorSprites(family, id, row, sprites, npc);
    DecodeRoute(npc, row, module, header, executable);
    if (!npc.waypoints.empty() && sprites.Available(id, 1u)) npc.motion = sprites.Animation(id, 1u);
    area.placements.push_back(std::move(npc));
}

void Actor(FieldMap& area, ByteSpan module, usize offset, ByteSpan row, const FieldGuard& guard, ByteSpan header,
           ByteSpan executable, const AreaSprites& sprites) {
    const auto family = Octet(module, offset) >> 4u;
    if (family == 12u || family == 13u || family > 14u) return;
    if (family == 10u || family == 11u) {
        DecodePanelActor(area, family, offset, row, guard);
    } else if (family == 14u) {
        DecodePropActor(area, offset, row, guard);
    } else if (family == 6u) {
        DecodeDirectSpriteActor(area, offset, row, guard);
    } else {
        DecodeStandardActor(area, family, module, offset, row, guard, header, executable, sprites);
    }
}

usize HeaderOffset(ByteSpan executable, usize index) {
    return OffsetOf(Region(executable, kAreaDirectoryOffset + index * 4u, 4u), 0u);
}

ByteSpan FieldHeader(ByteSpan module, ByteSpan executable, usize index) {
    return Region(module, HeaderOffset(executable, index), kFieldHeaderBytes);
}

} // namespace

std::array<Opt<u16>, 8> ScriptedActors(const bof3::retail::EmiArchive& archive, ByteSpan executable, usize index) {
    std::array<Opt<u16>, 8> result{};
    const auto module = Entry(archive, kOverlayBase);
    Opt<u32> duel_position;
    WalkActors(module, FieldHeader(module, executable, index), [&](usize, ByteSpan row, const FieldGuard&) {
        const auto family = Octet(row, 0u) >> 4u;
        // The Garr duel replaces the party sprite at the same coordinates with a local battle actor.
        if (index == kGarrDuelAreaIndex && family == 6u && Octet(row, 1u) == 2u) {
            duel_position = core::LoadLe<u32>(row.data() + 4u);
        }
        if (family == 0u && duel_position && *duel_position == core::LoadLe<u32>(row.data() + 6u)) {
            result[0] = Big(row, 1u);
        }
        if (family != 7u) return;
        const auto slot = Octet(row, 16u);
        if (slot < result.size() && !result[slot]) result[slot] = Big(row, 1u);
    });
    return result;
}

void DecodeFieldActors(const bof3::retail::EmiArchive& archive, ByteSpan executable, usize index,
                       const bof3::retail::WordGrid& stage_texture, Span<const u16> stage_palette, FieldMap& area) {
    const auto module = Entry(archive, kOverlayBase);
    const usize hdr_off = HeaderOffset(executable, index);
    const auto header = Region(module, hdr_off, kFieldHeaderBytes);
    actors::DecodeAreaModels(archive, module, header, hdr_off, stage_texture, stage_palette, area);
    actors::DecodePortals(area, module, header);
    actors::DecodeInteractions(area, module, header);
    const AreaSprites sprites(archive);
    const auto state = WalkActors(module, header, [&](usize at, ByteSpan row, const FieldGuard& guard) {
        Actor(area, module, at, row, guard, header, executable, sprites);
    });
    area.initial_chapter = state.chapter.value_or(1u);
    area.last_room = state.last_room;
}

void ConnectFieldEntrances(std::vector<FieldMap>& areas) {
    std::vector<Opt<Vec2>> arrivals(areas.size());
    for (usize source = 0; source < areas.size(); ++source) {
        std::erase_if(areas[source].placements, [&](const Placement& p) {
            if (p.kind != PlacementKind::Warp || p.return_to_previous) return false;
            if (p.value >= areas.size() || !Inside(areas[p.value], p.destination)) return true;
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
